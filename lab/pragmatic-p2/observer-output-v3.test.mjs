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
function beacon(){const f=frame();f.page.downlink=[{...p.downlink[0],mac:id,receiver_bssid:ap,target_bssid:alt,target_context_at_receive:5,target_context_current:5,association_epoch_at_receive:1,association_epoch_current:1,compatible_request_sent_ms:9998,received_ms:9999,last_received_ms:9999,receive_age_ms:1,last_receive_age_ms:1,fresh:true,rsni_raw:36,rsni_status:'in_range',standard_rsni_db_x2:16,possible_repeat:false,possible_repeat_count:0,report_late:false,report_incapable:false,report_refused:false,report_metadata:{...p.downlink[0].report_metadata,'rep-mode':0},quality:clone(p.downlink[1].quality)}];f.page.pagination.downlink=pg(1);return f}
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

const runBoth=frames=>[show2(frames),h(frames)].map(x=>{
 assert.equal(x.inputStatus,'parsed_projection');
 return x.observation;
});
const series=(count,start=10000,step=1)=>Array.from({length:count},(_,i)=>frame(start+i*step));
const requestTie=f=>{const other=clone(f);other.page.pagination.requests.offset=1;return other};
const setReads=(o,n)=>Object.assign(o.stability.coverage,{usableReads:n,spanMs:n-1});
check('P2514 account for every retained, discarded, reset and tied frame',()=>{
 const fs=series(255),end=[...fs,requestTie(fs.at(-1))];
 for(const o of runBoth(end))assert.equal(o.stability.coverage.usableReads,255);
 reject(end,o=>setReads(o,256));
 reject(series(256),o=>o.stability.coverage.breakReason='invalid_page');
 const bad=frame(9999);bad.page.mode='invalid';
 for(const o of runBoth([bad,...fs]))assert.equal(o.stability.coverage.breakReason,'invalid_page');
 const pair=[frame(),requestTie(frame())];
 for(const o of runBoth([...series(254,10001),...pair]))assert.equal(o.stability.coverage.windowDiscardedFrames,254);
 reject(pair,o=>Object.assign(o.stability.coverage,{windowDiscardedFrames:255,windowBoundary:'bounded_suffix'}));
 const earlier=[frame(9999),frame(9999,5),...series(254)];
 for(const o of runBoth(earlier))assert.equal(o.stability.coverage.breakReason,'equal_clock_association_conflict');
 reject(earlier,o=>setReads(o,255));
 for(const o of runBoth([...series(254,10001),frame(),frame(10000,5)])){
  assert.equal(o.stability.coverage.usableReads,0);
  assert.equal(o.stability.coverage.windowDiscardedFrames,254);
 }
});
check('P2514 elapsed budget includes the break preceding the useful sequence',()=>{
 const spaced=(span,base)=>Array.from({length:13},(_,i)=>frame(base+Math.floor(i*span/12)));
 const gap=[frame(),...spaced(54999,15001)];
 for(const o of runBoth(gap))assert.equal(o.stability.coverage.breakReason,'capture_gap');
 reject(gap,o=>o.stability.coverage.spanMs=55000);
 const broken=[{...frame(),query:null},...spaced(59999,10001)];
 for(const o of runBoth(broken))assert.equal(o.stability.coverage.breakReason,'invalid_frame');
 reject(broken,o=>o.stability.coverage.spanMs=60000);
 for(const o of runBoth(spaced(60000,10000)))assert.equal(o.stability.coverage.spanMs,60000);
 for(const why of ['invalid_input','unavailable','clock_reversed','segment_changed'])
  reject([frame()],o=>o.stability.coverage.breakReason=why);
});
check('P2514 filtered coverage, mixed scopes and directional signatures',()=>{
 const mixed=frame();mixed.page.pagination.uplink.offset=mixed.page.pagination.downlink.offset=1;
 const mixedPair=[partial(),mixed];
 for(const o of runBoth(mixedPair))assert.deepEqual([o.queryScope,o.coverage.requests],['unknown','unknown']);
 reject(mixedPair,o=>o.queryScope='filtered');
 const diff=partial();diff.page.uplink[0].ap_context++;
 for(const o of runBoth([partial(),diff]))assert.deepEqual([o.temporal.associationConflict,o.temporal.signalConflict],[true,false]);
 reject([partial(),diff],o=>o.temporal.signalConflict=true);
 const a=beacon();a.query.scope='filtered';
 const b=clone(a);b.page.downlink[0].rsni_raw++;b.page.downlink[0].standard_rsni_db_x2++;
 for(const o of runBoth([a,b]))assert.deepEqual([o.temporal.alternativeConflict,o.alternative.rcpiDbm],[true,null]);
 for(const o of runBoth([frame(),requestTie(frame())]))assert.equal(o.temporal.alternativeConflict,false);
});
check('P2514 prior measurement can survive a reset but cannot precede window start',()=>{
 const a=beacon(),bad=frame(10001);bad.page.mode='invalid';
 for(const mask of [1,2,3]){
  const b=reread(a,10002);
  if(mask&1)b.page.uplink[0].collected_signal_dbm=-92;
  if(mask&2)Object.assign(b.page.downlink[0],{rcpi_raw:100,standard_rcpi_dbm_x2:-120});
  const x=clone(h([a,b])),y=h([a,bad,b]).observation;
  assert.deepEqual([y.stability.coverage.usableReads,y.stability.coverage.breakReason],[1,'invalid_page']);
  assert.deepEqual([y.measurementConflicts.signal,y.measurementConflicts.alternative],[!!(mask&1),!!(mask&2)]);
  assert.equal(show2([a,bad,b]).observation,null);
  setReads(x.observation,1);
  assert(!validateOutputV3(x));assert.throws(()=>readOutputV3(x),TypeError);
 }
 const seq=series(255),end=reread(seq.at(-1),10255);
 end.page.uplink[0].collected_signal_dbm=-92;
 assert.equal(h([...seq,end]).observation.measurementConflicts.signal,true);
});
check('P2514 age is strictly below the largest representable TTL',()=>{
 const max=Number.MAX_SAFE_INTEGER,a=frame(max-1);
 a.page.uplink_collection_ttl_ms=max;
 Object.assign(a.page.uplink[0],{collected_ms:0,collection_age_ms:max-1});
 for(const o of runBoth([a]))assert.equal(o.signal.collectionAgeMs,max-1);
 reject([a],o=>o.signal.collectionAgeMs=max);
});
check('P2514 distinct witnesses respect frame budget and reception age',()=>{
 const a=beacon(),bad=frame(10001);bad.page.mode='invalid';
 const b=reread(a,10002);
 Object.assign(b.page.downlink[0],{rcpi_raw:100,standard_rcpi_dbm_x2:-120});
 const x=clone(h([a,bad,b]));
 const c=x.observation.stability.coverage;
 Object.assign(c,{windowDiscardedFrames:253,windowBoundary:'bounded_suffix'});
 assert(validateOutputV3(x));
 c.windowDiscardedFrames++;
 assert(!validateOutputV3(x));
 Object.assign(c,{windowDiscardedFrames:0,windowBoundary:'input_start',breakReason:'capture_gap'});
 assert(!validateOutputV3(x));
 const y=clone(h([a,b]));
 y.observation.stability.coverage.spanMs=5000;
 assert(!validateOutputV3(y));
 y.observation.stability.coverage.spanMs=4999;
 assert(validateOutputV3(y));
});
assert.equal(n,22);

check('P2516 duration and redundant correlation fields gate usable beacons',()=>{
 const good=beacon();
 const faults=[
  d=>d.report_metadata.duration=65536,
  d=>d.report_metadata.duration=Number.MAX_SAFE_INTEGER,
  ...[0,2,'1',null].map(count=>d=>d.correlation_candidates=count),
  ...[10000,-1,1.5,'9998',null].map(t=>d=>d.compatible_request_sent_ms=t)
 ];
 for(const apply of faults){
  const bad=clone(good),d=bad.page.downlink[0];apply(d);
  for(const o of runBoth([bad]))assert.deepEqual([o.signal.value,o.alternative.rcpiDbm],[-53,null]);
  Object.assign(d,{rcpi_raw:100,standard_rcpi_dbm_x2:-120});
  for(const o of runBoth([bad,reread(good)]))
   assert.deepEqual([o.signal.value,o.alternative.rcpiDbm],[-53,-41]);
 }
 for(const duration of [0,65535])for(const sent of [undefined,9998,9999]){
  const f=clone(good),d=f.page.downlink[0];d.report_metadata.duration=duration;
  if(sent===undefined){delete d.compatible_request_sent_ms;delete d.correlation_candidates}
  else{d.compatible_request_sent_ms=sent;d.correlation_candidates=1}
  for(const o of runBoth([f]))assert.equal(o.alternative.rcpiDbm,-41);
 }
});
check('P2516 unusable scalar objects do not make JSON key order observable',()=>{
 for(const key of ['receiver_context_at_receive','association_epoch_at_receive','receiver_freq_at_receive_mhz',
                   'target_context_at_receive','target_freq_at_receive_mhz']){
  const a=beacon(),bad=clone(a.page.downlink[0]);
  bad.target_bssid='02:ac:ca:01:01:03';bad[key]={one:1,two:2};
  a.page.downlink.push(bad);a.page.pagination.downlink.returned++;
  const b=clone(a);b.page.downlink[1][key]={two:2,one:1};
  assert.deepEqual(a,b);assert.notEqual(JSON.stringify(a),JSON.stringify(b));
  const expected=runBoth([a]);
  for(const o of expected)assert.deepEqual([o.signal.value,o.alternative.rcpiDbm],[-53,-41]);
  for(const frames of [[a,b],[b,a],[a,a]])assert.deepEqual(runBoth(frames),expected);
 }
});
assert.equal(n,24);

check('P2518 not_provided describes the absence of the metadata block',()=>{
 const name='synthetic-radio';
 const metadata={expected:[{name,bssid:ap,freq:2462}],nodes:{[name]:{bssid:ap,freq:2462,load:0,noise:-97}}};
 for(const [produce,validate,read] of [[h2,validateOutputV2,readOutputV2],[h3,validateOutputV3,readOutputV3]]){
  const absent=produce(input()).observation.metadata;
  assert.deepEqual([absent.capabilityStatus,absent.roster,absent.channels],['not_provided','unknown',[]]);
  const z=clone(produce({...input(),metadata})),m=z.observation.metadata;
  assert.deepEqual([m.capabilityStatus,m.roster,m.channels.length],['absent_invalid_or_ambiguous','match_observed',1]);
  m.capabilityStatus='not_provided';
  assert(!validate(z));assert.throws(()=>read(z),TypeError);
  m.roster='unknown';assert(!validate(z));
  m.roster='mismatch_observed';m.channels=[];assert(!validate(z));
 }
});
assert.equal(n,25);

check('P2520 conflict witness exists in final band or retained prefix',()=>{
 // Enumerate the possible band histories for each exact transition count.
 // Construct the latest possible same-band witness independently of the reader.
 const make=(t,b=2,received=t,mask=0,first=false)=>{
  const f=b===2?beacon():frame(t,b),now=100000+t,at=100000+received;
  f.page.monotonic_ms=now;f.page.uplink_collection_ttl_ms=70000;f.page.report_ttl_ms=30000;
  Object.assign(f.page.uplink[0],{collected_ms:mask&1?at:now,collection_age_ms:mask&1?now-at:0,collected_signal_dbm:first&&mask&1?-86:-53});
  if(b===2){
   const time=mask&2?at:now,d=f.page.downlink[0];
   Object.assign(d,{received_ms:time,last_received_ms:time,receive_age_ms:now-time,last_receive_age_ms:now-time,compatible_request_sent_ms:time-2,rcpi_raw:first&&mask&2?100:138,standard_rcpi_dbm_x2:first&&mask&2?-120:-82,interpretation:"standard_unverified"});
   delete d.legacy_alternative_dbm;
  }
  return f;
 };
 const templates=[1,2,3].map(m=>h([make(0,2,0,m,true),make(1,2,0,m)]).observation);
 const edit=(x,m)=>{const z=clone(x);for(const k of ['measurementConflicts','signal','signalLevel','alternative'])z.observation[k]=clone(templates[m-1][k]);return z};
 const verify=(x,ok)=>{assert.equal(validateOutputV3(x),ok,"P2520 witness representability");if(ok)assert.deepEqual(readOutputV3(x),x);else assert.throws(()=>readOutputV3(x),TypeError)};
 let positives=0,negatives=0;
 for(let len=2;len<=13;len++){
  const best=Array(len).fill(null);
  for(let bits=0;bits<2**(len-1);bits++){
   const bands=Array.from({length:len},(_,i)=>i===len-1||bits&(1<<i)?2:5);
   const changes=bands.slice(1).filter((b,i)=>b!==bands[i]).length;
   const j=bands.lastIndexOf(2,len-2);
   if(!best[changes]||j>best[changes].j)best[changes]={j,bands};
  }
  for(let k=0;k<len;k++){
   const {j,bands}=best[k],spans=new Set([len-1,5000*(len-1),5000*(len-1)-1]);
   for(let i=1;i<len;i++)for(const off of [-1,0,1])if(5000*i+off<=5000*(len-1))spans.add(5000*i+off);
   for(const span of spans){
    const ts=[0];let rest=span-(len-1);
    for(let i=1;i<len;i++){const take=Math.min(rest,4999);rest-=take;ts.push(ts.at(-1)+1+take)}
    const plain=h(bands.map((b,i)=>make(ts[i],b)));
    assert.equal(plain.observation.stability.observedChanges,k);
    for(const m of [1,2,3]){
     const ok=j>=0&&(!(m&2)||span-ts[j]<5000),z=edit(plain,m);
     if(ok){
      const actual=h(bands.map((b,i)=>i===j||i===len-1?make(ts[i],b,ts[j],m,i===j):make(ts[i],b)));
      assert.deepEqual(actual,z);assert.equal(show2(bands.map((b,i)=>i===j||i===len-1?make(ts[i],b,ts[j],m,i===j):make(ts[i],b))).observation,null);
      positives++;
     }else negatives++;
     verify(z,ok);
    }
   }
  }
 }
 assert.deepEqual([positives,negatives],[6299,253]);
 const invalid=make(1);invalid.page.mode='invalid';
 const padding=n=>Array.from({length:n},()=>({...make(0),segment:'discarded'}));
 verify(edit(h([make(0),make(5001,5),make(5002)]),2),false);
 verify(edit(h([invalid,make(2,5),make(5001)]),2),false);
 for(const m of [1,2,3]){
  verify(edit(h([...padding(253),invalid,make(2,5),make(3)]),m),false);
  const actual=h([...padding(252),make(0,2,0,m,true),invalid,make(3,5),make(4999,2,0,m)]);
  verify(actual,true);assert.deepEqual([actual.observation.measurementConflicts.signal,actual.observation.measurementConflicts.alternative],[!!(m&1),!!(m&2)]);
 }
 for(const len of [32,33,34,255,256])for(const elapsed of [4999,5000]){
  for(const repeat of [false,true]){
   const bands=Array.from({length:len},(_,i)=>((len-1-i-(repeat&&i<len-1?1:0))%2===0)?2:5);
   const j=bands.lastIndexOf(2,len-2),ts=bands.map((_,i)=>i===len-1?j+elapsed:i);
   const actual=h(bands.map((b,i)=>i===j||i===len-1?make(ts[i],b,ts[j],3,i===j):make(ts[i],b)));
   assert.deepEqual([actual.observation.measurementConflicts.signal,actual.observation.measurementConflicts.alternative],[true,elapsed<5000]);verify(actual,true);
  }
 }
});

check('P2521 capability key requires a record while ambiguity stays explicit',()=>{
 for(const produce of [h2,h3]){
  const meta=metadata=>produce({...input(),metadata}).observation.metadata;
  for(const x of [null,4,'x',[],false])assert.equal(meta({clients:{a:{[id]:x}}}).capabilityStatus,'absent_invalid_or_ambiguous','P2521 malformed client record');
  assert.equal(meta({clients:{a:{[id]:{}},b:{[id.toUpperCase()]:null}}}).capabilityStatus,'absent_invalid_or_ambiguous');
  assert.equal(meta({clients:{a:{[id]:{}}}}).capabilityStatus,'single_declared_key');
  assert.equal(meta({clients:{a:{[id.toUpperCase()]:{'bss-transition-management':false}}}}).capabilities.btm,false);
  assert.equal(meta(null).capabilityStatus,'not_provided');
 }
});
check('P2521 optional correlation and beacon fields gate comparable measurements',()=>{
 const good=beacon();good.page.downlink[0].interpretation='standard_unverified';delete good.page.downlink[0].legacy_alternative_dbm;
 // Shift reception and reading together to expose exact 15-second boundaries.
 Object.assign(good.page.downlink[0],{received_ms:50000,last_received_ms:50000,compatible_request_sent_ms:35001,receive_age_ms:1,last_receive_age_ms:1});
 good.page.monotonic_ms=50001;Object.assign(good.page.uplink[0],{collected_ms:50000,collection_age_ms:1});
 const assess=(mutate,ok)=>{
  const b=clone(good);mutate(b.page.downlink[0]);for(const o of runBoth([b]))assert.deepEqual([o.signal.value,o.alternative.rcpiDbm],[-53,ok?-41:null],"P2521 optional RF consistency");
  if(!ok){Object.assign(b.page.downlink[0],{rcpi_raw:100,standard_rcpi_dbm_x2:-120});for(const o of runBoth([b,reread(good,50002)]))assert.deepEqual([o.signal.value,o.alternative.rcpiDbm],[-53,-41])}
 };
 for(const age of [14999,15000,15001])assess(d=>d.compatible_request_sent_ms=d.received_ms-age,age===14999);
 for(const k of ['compatible_request_sent_ms','compatible_request_id','compatible_requested_mode'])assess(d=>delete d[k],true);
 for(const v of [0,-1,1.5,null,'1',Number.MAX_SAFE_INTEGER+1])assess(d=>d.compatible_request_id=v,false);
 for(const v of [1,Number.MAX_SAFE_INTEGER])assess(d=>d.compatible_request_id=v,true);
 for(const v of [0,1,2,3,-1,1.5,'1',null])assess(d=>d.compatible_requested_mode=v,[0,1,2].includes(v));
 assess(d=>d.pending_request_id_at_receive=9,false);assess(d=>d.pending_request_outcome_current='success',false);
 for(const [k,max] of [['report-info',255],['antenna-id',255],['parent-tsf',65535]]){
  assess(d=>delete d.report_metadata[k],true);
  for(const v of [0,max,max+1,-1,null,'0',0.5])assess(d=>d.report_metadata[k]=v,v===0||v===max);
 }
});
assert.equal(n,28);
