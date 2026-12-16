// SPDX-License-Identifier: GPL-2.0-only
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {describeHistoricalV3 as h3,describeSyntheticV3 as s3} from './observer-output-v3.mjs';
import {readOutputV3,validateOutputV3} from './observer-output-v3-schema.mjs';
import {describeHistoricalV2 as h2,describeSyntheticV2 as s2} from './observer-output-v2.mjs';
import {readOutputV2,validateOutputV2} from './observer-output-v2-schema.mjs';
const load=n=>JSON.parse(readFileSync(new URL('../pragmatic-rf/'+n,import.meta.url),'utf8'));
const p=load('r24-serializer-fixtures.json').pages[0],id='02:ca:fe:aa:bb:cc',ap='02:ac:ca:01:01:01',alt='02:ac:ca:01:01:02';
const pg=n=>({offset:0,returned:n,has_more:false});
function frame(t=10000,b=2){
 return {segment:'audit',query:{scope:'unfiltered'},page:{...p,monotonic_ms:t,uplink:[{...p.uplink[2],mac:id,bssid:b===2?ap:alt,freq_mhz:b===2?2462:5745,ap_context:b,association_epoch:1,collected_ms:t-1,collection_age_ms:1}],downlink:[],request_history:{...p.request_history,requests:[]},pagination:{...p.pagination,uplink:pg(1),downlink:pg(0),requests:pg(0)}}};
}
const input=(frames=[frame()],clientId=id)=>({kind:'historical_p1',frames,clientId});
const h=frames=>h3(input(frames));
const show2=frames=>h2(input(frames));
const clone=structuredClone;
const perm=xs=>xs.length<2?[xs]:xs.flatMap((x,i)=>perm(xs.filter((_,j)=>j!==i)).map(p=>[x,...p]));
const empty=()=>{const f=frame();f.page.uplink=[];f.page.pagination.uplink=pg(0);return f};
const partial=()=>{const f=frame();f.query.scope='filtered';return f};
const ambiguous=()=>{const f=frame();f.page.uplink.push({...f.page.uplink[0],bssid:alt});f.page.pagination.uplink=pg(2);return f};
function beacon(){const f=frame();f.page.downlink=[{...p.downlink[0],mac:id,receiver_bssid:ap,target_bssid:alt,target_context_at_receive:5,target_context_current:5,association_epoch_at_receive:1,association_epoch_current:1,received_ms:9999,last_received_ms:9999,receive_age_ms:1,last_receive_age_ms:1,fresh:true,rsni_raw:36,rsni_status:'in_range',standard_rsni_db_x2:16,possible_repeat:false,possible_repeat_count:0,report_late:false,report_incapable:false,report_refused:false,report_metadata:{...p.downlink[0].report_metadata,'rep-mode':0},quality:clone(p.downlink[1].quality)}];f.page.pagination.downlink=pg(1);return f}
function reread(f,t=10001){const a=clone(f);a.page.monotonic_ms=t;for(const u of a.page.uplink)u.collection_age_ms=t-u.collected_ms;for(const d of a.page.downlink)d.receive_age_ms=d.last_receive_age_ms=t-d.received_ms;return a}
const reject=(frames,edit)=>{for(const [produce,validate,read] of [[h,validateOutputV3,readOutputV3],[show2,validateOutputV2,readOutputV2]]){const z=clone(produce(frames));edit(z.observation);assert.equal(validate(z),false);assert.throws(()=>read(z),TypeError)}};
let n=0;function check(name,f){f();n++;console.log('Z PASS P259 '+name)}
check('explicit V3 and V2 strict version isolation',()=>{const a=h(),b=show2();assert.equal(a.contract,'pragmatic_observer_output_v3');assert.equal(a.version,3);assert(validateOutputV3(a));assert(validateOutputV2(b));assert(!validateOutputV2(a));assert(!validateOutputV3(b));assert.throws(()=>readOutputV2(a),TypeError);assert.throws(()=>readOutputV3(b),TypeError);assert(Object.isFrozen(a.observation.measurementConflicts));assert.equal(a.action,false);assert.equal(a.authority,false)});
check('missing and invalid query consistently unavailable including tied permutations',()=>{const a=frame();for(const q of [undefined,null,false,[],{},'unfiltered',{scope:'bad'}]){const b=frame();if(q===undefined)delete b.query;else b.query=q;for(const fs of [[b],[a,b],[b,a]])for(const produce of [h,show2]){const x=produce(fs);assert.equal(x.inputStatus,'unavailable_or_invalid');assert.equal(x.observation,null)}}for(const produce of [h,show2]){const b=frame();b.query.scope='unknown';assert.equal(produce([b]).observation.association,'partial_or_filtered')}});
check('temporal impossible span counts and saturation rejected',()=>{for(const edit of [o=>o.stability.coverage.spanMs=60000,o=>{o.stability.coverage.usableReads=2;o.stability.coverage.spanMs=0},o=>o.stability.coverage.capacityLimited=true,o=>{o.stability.pattern='unknown';o.stability.observedChanges=null}])reject([frame()],edit);for(const f of [empty(),partial()])reject([f],o=>{o.stability.coverage.usableReads=1;o.stability.coverage.spanMs=0});reject([frame(),frame(10001)],o=>o.stability.coverage.spanMs=5001)});
check('temporal valid bounds and actual truncation',()=>{for(const m of [1,32,33,256]){const fs=Array.from({length:m},(_,i)=>frame(10000+200*i,i%2?5:2));const a=h(fs);assert(validateOutputV3(a));assert.equal(a.observation.stability.coverage.usableReads,m);assert.equal(a.observation.stability.coverage.capacityLimited,m>32);assert.equal(a.observation.stability.observedChanges,Math.min(31,m-1))}assert.equal(h([frame(),frame(15000)]).observation.stability.coverage.spanMs,5000)});
check('causal reasons and flags rejected when contradictory',()=>{reject([empty()],o=>o.signal.reason='ambiguous_visible_page');const f=frame();f.page.pagination.downlink.offset=1;reject([f],o=>o.alternative.reason='multiple_usable_reports');reject([frame()],o=>{o.temporal.status='equal_clock_conflict';o.temporal.signalConflict=true});reject([frame(),frame(10000,5)],o=>o.signal.reason='not_seen_visible_page');reject([frame()],o=>o.temporal.status='equal_clock_conflict');reject([frame()],o=>o.coverage.requests='unknown');reject([ambiguous()],o=>o.alternative.reason='no_usable_report')});
check('requests-only tie remains legitimate and distinct',()=>{const a=frame(),b=frame();b.page.pagination.requests.offset=1;for(const g of perm([a,b])){const x=h(g).observation;assert.equal(x.coverage.requests,'unknown');assert.deepEqual(x.temporal,{status:'equal_clock_conflict',associationConflict:false,signalConflict:false,alternativeConflict:false});assert.equal(x.signal.value,-53);assert(validateOutputV3(h(g)))}});
check('V3 persistent collection conflict explicit with independent band and recovery',()=>{const a=frame(),b=frame();b.page.uplink[0].collected_signal_dbm=-92;for(const g of perm([a,b]))for(const side of [a,b]){const x=h([...g,reread(side)]);assert.equal(x.observation.signal.value,null);assert.equal(x.observation.signal.reason,'conflicting_collection_in_window');assert.equal(x.observation.measurementConflicts.signal,true);assert.equal(x.observation.bandGHz,2.4);assert.equal(x.observation.temporal.status,'no_equal_clock_conflict_observed');assert.equal(show2([...g,reread(side)]).observation,null);const clean=h([side,reread(side)]);assert.equal(clean.observation.measurementConflicts.signal,false);assert.notDeepEqual(x,clean);const z=clone(x);z.observation.measurementConflicts.signal=false;assert(!validateOutputV3(z))}assert.equal(h([a,b,frame(10001)]).observation.signal.value,-53);assert.equal(h([a,b,{...reread(b),segment:'new'}]).observation.signal.value,-92)});
check('V3 persistent beacon conflict explicit with independent RSSI',()=>{const a=beacon(),b=clone(a);Object.assign(b.page.downlink[0],{rcpi_raw:100,standard_rcpi_dbm_x2:-120});assert.equal(h([a]).observation.alternative.rcpiDbm,-41);for(const g of perm([a,b]))for(const side of [a,b]){const x=h([...g,reread(side)]);assert.equal(x.observation.measurementConflicts.alternative,true);assert.equal(x.observation.alternative.reason,'conflicting_reception_in_window');assert.equal(x.observation.alternative.rcpiDbm,null);assert.equal(x.observation.signal.value,-53);assert.equal(show2([...g,reread(side)]).observation,null);const z=clone(x);z.observation.measurementConflicts.alternative=false;assert(!validateOutputV3(z))}});
check('V3 invalid earlier tied page never masquerades as clean history',()=>{const a=frame(),b=frame();b.page.pagination.uplink.returned=2;const tail=[frame(10001,5),frame(10002)];for(const g of perm([a,b])){const x=h([...g,...tail]);assert.equal(x.observation.stability.observedChanges,1);assert.equal(x.observation.stability.coverage.breakReason,'invalid_page');assert.notDeepEqual(x,h(tail));assert.notDeepEqual(x,h([a,...tail]))}});
check('V3 flags cannot claim conflict in absence or ordinary scalar',()=>{for(const f of [empty(),partial(),frame(),beacon()])for(const k of ['signal','alternative']){const z=clone(h([f]));z.observation.measurementConflicts[k]=true;assert(!validateOutputV3(z))}});
check('native and serializer fixtures retain both explicit versions',()=>{const native=load('r24-native-report-fixtures.json');for(let i=1;i<=native.frames.length;i++){const f=input(native.frames.slice(0,i),'02:00:00:00:00:01');assert(validateOutputV2(h2(f)));assert(validateOutputV3(h3(f)))}for(const page of load('r24-serializer-fixtures.json').pages)for(const scope of ['unfiltered','filtered','unknown']){const fs=[{segment:'audit',page,query:{scope}}];assert(validateOutputV2(show2(fs)));assert(validateOutputV3(h(fs)))}});
check('synthetic output exact apart from explicit version',()=>{const obs=[0,1,2,3].map(t=>({kind:'synthetic_comparable_pair',client:'a',tick:t,session:1,context:1,epoch:1,band:2,pairSession:1,pairContext:1,pairEpoch:1,pairBand:2,sampleTick:t,complete:true,ambiguous:false,current:-70-t,target:-65+t}));const input={kind:'synthetic_forecast_experiment',observations:obs},a=s3(input),b=s2(input);assert.deepEqual(a,{...b,contract:'pragmatic_observer_output_v3',version:3});assert.equal(a.observation,null);assert.equal(a.prediction.decisionTarget,null);assert(validateOutputV3(a))});
check('P2512 downlink coverage conflict cannot be attributed only to requests',()=>{
 const a=frame(),b=frame();b.page.pagination.downlink.offset=1;
 for(const g of perm([a,b])){
  const x=h(g).observation;assert.equal(x.coverage.downlink,'unknown');assert.equal(x.temporal.alternativeConflict,true);
  reject(g,o=>{o.temporal.alternativeConflict=false;o.alternative.reason='downlink_coverage_incomplete'});
 }
 const c=frame();c.page.pagination.requests.offset=1;const x=h([a,c]);assert.equal(x.observation.temporal.alternativeConflict,false);assert(validateOutputV3(x));
});
check('P2512 V9 target binding and reception conflicts cannot masquerade as a singleton',()=>{
 const a=beacon(),b=clone(a);Object.assign(b.page.downlink[0],{target_context_at_receive:6,target_context_current:6,target_freq_at_receive_mhz:5765,target_freq_current_mhz:5765,target_freq_mhz:5765,report_primary_freq_mhz:5765});b.page.downlink[0].report_metadata.channel=153;
 for(const g of perm([a,b])){
  const x=h(g);assert.equal(x.observation.temporal.alternativeConflict,true);assert.equal(x.observation.alternative.rcpiDbm,null);assert.equal(x.observation.signal.value,-53);assert.notDeepEqual(x,h([a]));
  for(const side of [a,b]){const y=h([...g,reread(side)]);assert.equal(y.observation.measurementConflicts.alternative,true);assert.equal(y.observation.alternative.rcpiDbm,null);assert.notDeepEqual(y,h([side,reread(side)]))}
 }
 const fresh=reread(b);Object.assign(fresh.page.downlink[0],{received_ms:10000,last_received_ms:10000,receive_age_ms:1,last_receive_age_ms:1});assert.equal(h([a,b,fresh]).observation.alternative.rcpiDbm,-41);
});
check('P2512 distinct measurement conflicts coexist without asserting association conflict',()=>{
 const a=beacon(),b=clone(a);b.page.uplink[0].collected_signal_dbm=-92;Object.assign(b.page.downlink[0],{rcpi_raw:100,standard_rcpi_dbm_x2:-120});
 for(const g of perm([a,b]))for(const side of [a,b]){
  const x=h([...g,reread(side)]).observation;assert.deepEqual(x.measurementConflicts,{scope:'bounded_suffix_usable_measurements_only',signal:true,alternative:true});assert.equal(x.signal.value,null);assert.equal(x.alternative.rcpiDbm,null);assert.equal(x.bandGHz,2.4);assert.equal(x.temporal.associationConflict,false);assert.equal(x.stability.observedChanges,0);
 }
});
check('P2512 final tie permutation stress across page and evidence dimensions',()=>{
 const a=frame(),b=frame(10000,5),c=frame();c.page.uplink[0].collected_signal_dbm=-92;
 const d=frame();d.page.pagination.requests.offset=1;
 const e=frame();e.page.pagination.downlink.offset=1;
 const f=frame();f.page.pagination.uplink.returned=2;
 const g=frame();delete g.query;
 const j=frame();j.query.scope='unknown';
 const k=frame();k.page.uplink[0].bssid='00:00:00:00:00:00';
 const shapes=[a,b,c,d,e,f,g,j,k,empty(),partial(),ambiguous(),beacon()];
 let count=0;
 for(const x of shapes)for(const y of shapes)for(const z of shapes){
  const list=[x,y,z],rotated=[z,x,y];
  for(const produce of [h,show2]){
   const left=produce(list),right=produce(rotated);assert.deepEqual(left,right);assert.equal(left.action,false);assert.equal(left.authority,false);count++;
  }
 }
 assert.equal(count,4394);
});
assert.equal(n,16);
