// SPDX-License-Identifier: GPL-2.0-only
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {report} from './report.mjs';
import {survey} from './diagnostics.mjs';
import {describeHistorical} from '../pragmatic-p2/observer-output.mjs';
const old=JSON.parse(readFileSync(new URL('./r24-serializer-fixtures.json',import.meta.url),'utf8'));
const p=old.pages[0],id='02:ca:fe:aa:bb:cc';
const pg=n=>({offset:0,returned:n,has_more:false});
function frame(t=10000,b=2,segment='audit'){
 const u={...p.uplink[2],mac:id,bssid:b===2?'02:ac:ca:01:01:01':'02:ac:ca:01:01:02',freq_mhz:b===2?2462:5745,ap_context:b,association_epoch:1,collected_ms:t-1,collection_age_ms:1};
 return {segment,query:{scope:'unfiltered'},page:{...p,monotonic_ms:t,uplink:[u],downlink:[],request_history:{...p.request_history,requests:[]},pagination:{...p.pagination,uplink:pg(1),downlink:pg(0),requests:pg(0)}}};
}
const show=frames=>describeHistorical({kind:'historical_p1',frames,clientId:id}).observation;
let n=0;function check(name,f){f();n++;console.log('Z PASS '+name)}
check('P25 identical equal-clock reread is idempotent',()=>{const a=frame();assert.deepEqual(show([a,a]),show([a]));assert.equal(show([a]).stability.coverage.usableReads,1)});
check('P25 final association tie symmetric and withheld',()=>{const a=frame(),b=frame(10000,5);for(const frames of [[a,b],[b,a]]){const x=show(frames);assert.equal(x.bandGHz,null);assert.equal(x.signal.value,null);assert.equal(x.alternative.rcpiDbm,null);assert.equal(x.temporal.associationConflict,true);assert.equal(x.stability.observedChanges,null)}assert.deepEqual(show([a,b]),show([b,a]))});
check('P25 same collection conflicting RSSI symmetric without erasing band',()=>{const a=frame(),b=frame();b.page.uplink[0].collected_signal_dbm=-92;b.page.uplink[0].signal_dbm=-92;for(const frames of [[a,b],[b,a]]){const x=show(frames);assert.equal(x.bandGHz,2);assert.equal(x.signal.value,null);assert.equal(x.signal.reason,'equal_clock_signal_conflict');assert.equal(x.temporal.signalConflict,true);assert.equal(x.temporal.associationConflict,false)}assert.deepEqual(show([a,b]),show([b,a]))});
check('P25 partial downlink tie never picks scalar and keeps uplink',()=>{const a=frame(),b=frame();b.page.pagination.downlink= {...pg(0),offset:1};const x=show([a,b]);assert.equal(x.temporal.alternativeConflict,true);assert.equal(x.signal.value,-53);assert.equal(x.alternative.rcpiDbm,null);assert.equal(x.alternative.coverage.downlink,'unknown');assert.deepEqual(x,show([b,a]))});
check('P25 subsequent ordered read recovers after conflict without inherited history',()=>{const x=show([frame(),frame(10000,5),frame(10001,5)]);assert.equal(x.bandGHz,5);assert.equal(x.signal.value,-53);assert.equal(x.stability.observedChanges,0);assert.equal(x.stability.coverage.usableReads,1)});
check('P25 history capacity lower bound and real sample span',()=>{for(const m of [1,32,33,64,256]){const x=show(Array.from({length:m},(_,i)=>frame(10000+200*i,i%2?5:2))).stability;assert.equal(x.observedChanges,Math.min(m-1,31));assert.equal(x.countMeaning,'observed_lower_bound_not_continuous');assert.equal(x.coverage.capacityLimited,m>32);assert.equal(x.coverage.usableReads,m);assert.equal(x.coverage.spanMs,200*(m-1))}});
check('P25 bounded suffix, restart and reverse do not inherit changes',()=>{for(const fs of [[frame(0),frame(61000,5)],[frame(10000),frame(10001,5,'new')],[frame(10000),frame(9999,5)]]){const x=show(fs).stability;assert.equal(x.observedChanges,0);assert.equal(x.coverage.usableReads,1);assert.equal(x.coverage.windowDiscardedFrames,1);assert.equal(x.coverage.windowBoundary,'bounded_suffix')}});
check('P25 capture gap threshold and break reason',()=>{for(const gap of [4999,5000,5001]){const x=show([frame(),frame(10000+gap,5)]).stability;assert.equal(x.observedChanges,gap<=5000?1:0);assert.equal(x.coverage.usableReads,gap<=5000?2:1);if(gap>5000)assert.equal(x.coverage.breakReason,'capture_gap')}});
const env=(t,attrs,basis='synthetic_common_origin')=>({kind:'survey',segment:'a',stream:'s',ifindex:2,frequency:2462,context:1,collectedMs:t,complete:true,counterBasis:basis,attrs:{IN_USE:true,...attrs}});
const e=(t,total,busy,basis)=>env(t,{TIME:String(total),TIME_BUSY:String(busy)},basis);
check('P25 survey valid common-origin and incompatible absolute bases',()=>{assert.equal(survey(e(1,100,20),e(101,200,70),101).occupation.value,50);for(const [a,b] of [[e(1,100,200),e(101,200,250)],[e(1,100,20),e(101,200,210)]])assert.equal(survey(a,b,101).occupation.value,null);assert.equal(survey(e(1,100,200),e(101,200,250),101).occupation.reason,'busy_absolute_exceeds_active')});
check('P25 survey unqualified counter basis not validated occupation',()=>{for(const [a,b] of [[e(1,100,20,'unknown'),e(101,200,70)],[e(1,100,20),e(101,200,70,'unknown')]]){const x=survey(a,b,101);assert.equal(x.occupation.value,null);assert.equal(x.occupation.reason,'counter_basis_unqualified');assert.equal(x.raw.TIME.value,'200')}});
check('P25 decoded counter reset and invalid component are not percentages',()=>{assert.equal(survey(e(1,100,20),e(101,90,30),101).occupation.value,null);const a=env(1,{TIME:'100',TIME_BUSY:'20',TIME_TX:'200'}),b=env(101,{TIME:'200',TIME_BUSY:'70',TIME_TX:'250'}),x=survey(a,b,101);assert.equal(x.occupation.value,50);assert.equal(x.tx.value,null);assert.equal(x.interference.value,null)});
assert.equal(n,11);
