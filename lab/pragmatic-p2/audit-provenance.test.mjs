// SPDX-License-Identifier: GPL-2.0-only
import assert from 'node:assert/strict';
import {simulate,decideFactory} from './simulator.mjs';
import {forecastFactory} from './trend.mjs';
import {forecastStudy} from './trend-study.mjs';
import {LIMITS,makeSample,makeObservation} from './synthetic-input.mjs';
const step=(extra={})=>({proxy:{2:-80,5:-50},truth:{2:-80,5:-50},utility:{2:10,5:90},accept:true,...extra});
const scenario=steps=>({name:'audit',family:'control',initialBand:2,steps});
const o=(tick,extra={})=>({kind:'synthetic_comparable_pair',client:'a',tick,session:1,context:1,epoch:1,band:2,pairSession:1,pairContext:1,pairEpoch:1,pairBand:2,sampleTick:tick,complete:true,ambiguous:false,current:-80,target:-55,...extra});
let n=0;function check(name,f){f();n++;console.log('Z PASS '+name)}
check('P25 delayed sample after accepted switch cannot be relabeled',()=>{for(const fault of [{sampleTick:0},{sampleTick:0,pairEpoch:2},{sampleTick:0,pairEpoch:2,pairBand:5,complete:true,ambiguous:false,kind:'synthetic_comparable_pair'}]){const r=simulate(scenario([step(),step({observation:fault})]),'threshold');assert.equal(r.metrics.accepted,1);assert.equal(r.rows[1].decision.kind,'abstain');assert.equal(r.rows[1].band,5);assert.equal(r.metrics.roundtrips10s,0)}});
check('P25 delayed sample across restart context and external band cannot be repaired',()=>{for(const e of [{restart:true,observation:{sampleTick:0,pairSession:2,complete:true}},{contextChange:true,observation:{sampleTick:0,pairContext:2,pairEpoch:2,complete:true}},{externalBand:5,observation:{sampleTick:0,pairEpoch:2,pairBand:5,complete:true}},{restart:true,contextChange:true,externalBand:5,observation:{sampleTick:0,pairSession:2,pairContext:2,pairEpoch:3,pairBand:5,complete:true}}]){const r=simulate(scenario([step({accept:false}),step(e)]),'threshold');assert.equal(r.rows[1].decision.kind,'abstain');assert.equal(r.metrics.accepted,0)}});
check('P25 generation and original oriented values are immutable under faults',()=>{const env={client:'a',tick:1,session:2,context:2,epoch:2,band:5},samples=[makeSample(step(),{session:1,context:1,epoch:1,band:2}),makeSample(step(),env)];const saved=structuredClone(samples);const x=makeObservation(samples,{sampleTick:0,pairSession:2,pairContext:2,pairEpoch:2,pairBand:5,complete:true},env);assert.equal(x.complete,false);assert.deepEqual([x.pairSession,x.pairContext,x.pairEpoch,x.pairBand,x.current,x.target],[1,1,1,2,-80,-50]);assert.deepEqual(samples,saved);const good=makeObservation(samples,{},env);assert.equal(good.complete,true);assert.deepEqual([good.current,good.target],[-50,-80]);for(const fault of [{pairSession:1},{pairContext:1},{pairEpoch:1},{pairBand:2},{complete:false},{sampleTick:null},{sampleTick:2}])assert.equal(makeObservation(samples,fault,env).complete,false)});
check('P25 direct policy rejects inconsistent band in same generation',()=>{const p=decideFactory('smart');assert.equal(p.decide(o(0)).kind,'hold');assert.equal(p.decide(o(1)).kind,'hold');assert.equal(p.decide(o(2,{band:5,pairBand:5})).reason,'band_generation_mismatch');assert.equal(p.decide(o(3,{band:5,pairBand:5})).reason,'band_generation_mismatch');for(const tick of [4,5])assert.equal(p.decide(o(tick,{band:5,pairBand:5,epoch:2,pairEpoch:2})).kind,'hold');assert.equal(p.decide(o(6,{band:5,pairBand:5,epoch:2,pairEpoch:2})).kind,'recommend')});
check('P25 direct forecast rejects inconsistent band and resets after new generation',()=>{const f=forecastFactory();for(const tick of [0,1,2])f(o(tick));assert.equal(f(o(3,{band:5,pairBand:5})).baseline,null);for(const tick of [4,5,6])assert.equal(f(o(tick,{band:5,pairBand:5,epoch:2,pairEpoch:2})).trend,null);assert(f(o(7,{band:5,pairBand:5,epoch:2,pairEpoch:2})).trend)});
check('P25 missing or mismatched pairBand invalid in both direct APIs',()=>{for(const e of [{pairBand:undefined},{pairBand:5}]){assert.equal(decideFactory('threshold').decide(o(0,e)).kind,'abstain');assert.equal(forecastFactory()(o(0,e)).baseline,null)}});
check('P25 119 and 120 generation events stay in derived domain',()=>{for(const m of [119,120])for(const flags of [{restart:true},{contextChange:true},{restart:true,contextChange:true}]){const s=scenario(Array.from({length:m},()=>step(flags)));assert.equal(simulate(s,'hold').metrics.abstain,0);assert.equal(forecastStudy(s).lastValue.issued,m)}assert.equal(LIMITS.session,121);assert.equal(LIMITS.context,121);assert.equal(LIMITS.epoch,361)});
check('P25 worst-case simultaneous changes and modeled accepts within domain',()=>{const s=scenario(Array.from({length:120},()=>step({contextChange:true,externalBand:2}))),r=simulate(s,'threshold');assert.equal(r.metrics.abstain,0);assert.equal(r.metrics.accepted,120);assert.equal(r.rows.at(-1).epoch,360);assert.equal(r.rows.at(-1).context,121);assert.equal(decideFactory('hold').decide(o(119,{session:121,context:121,epoch:361,pairSession:121,pairContext:121,pairEpoch:361})).kind,'hold');assert.equal(decideFactory('hold').decide(o(119,{epoch:362,pairEpoch:362})).kind,'abstain')});
check('P25 study and simulator share fault whitelist and validate finite inputs',()=>{const bads=[{observation:{current:-100,target:-5}},{observation:{band:5}},{observation:{truth:{2:-80,5:-50}}},{proxy:{2:-80,5:NaN}},{utility:{2:10,5:Infinity}},{restart:'true'},{contextChange:1}];for(const bad of bads){const s=scenario([step(),step(bad)]);assert.throws(()=>simulate(s,'hold'));assert.throws(()=>forecastStudy(s))}});
check('P25 fixed study validates all latent truth before any scoring',()=>{for(const truth of [{2:-80},{2:-80,5:null},{2:-80,5:Infinity},{2:-80,5:0},{2:-80,5:-128}]){const s=scenario([step(),step({truth})]);assert.throws(()=>forecastStudy(s),/truth/)}assert.throws(()=>forecastStudy(scenario([step(),step({externalBand:5})])),/fixed association/)});
check('P25 fixed study retains censoring and latent truth when future proxy absent',()=>{const s=scenario(Array.from({length:7},(_,i)=>step({proxy:{2:-70-i,5:i===6?null:-65+i},truth:{2:-70-i,5:-65+i}})));const r=forecastStudy(s);assert.equal(r.trend.scored,1);assert.equal(r.trend.currentAE,0);assert.equal(r.trend.targetAE,0);assert.equal(r.records[6].baseline,null);assert.equal(r.lastValue.issued,r.lastValue.scored+r.lastValue.censored);const z=forecastStudy({...s,steps:s.steps.map((x,i)=>i===6?{...x,truth:{2:-100,5:-100}}:x)});assert.deepEqual(z.records,r.records);assert.notDeepEqual(z.trend,r.trend)});
check('P25 fixed study generation repair remains invalid',()=>{const s=scenario([step(),step({restart:true,observation:{sampleTick:0,pairSession:2,complete:true}}),step()]);const r=forecastStudy(s);assert.equal(r.records[1].baseline,null);assert.equal(r.records[2].baseline.current,-80);assert.equal(r.action,false);assert.equal(r.authority,false)});
check('P2510 direct factory cannot consume same sample after any generation transition',()=>{
 const transitions=[{session:2,pairSession:2},{context:2,pairContext:2},{epoch:2,pairEpoch:2},{epoch:2,pairEpoch:2,band:5,pairBand:5},{session:2,pairSession:2,context:2,pairContext:2,epoch:2,pairEpoch:2,band:5,pairBand:5}];
 for(const e of transitions)for(const policy of ['hold','threshold','margin','persistence','smart']){
  const p=decideFactory(policy),a=p.decide(o(0));assert.notEqual(a.kind,'abstain');if(a.kind==='recommend')p.feedback(0,a.target,true);
  assert.equal(p.decide(o(1,{...e,sampleTick:0})).reason,'missing_stale_repeated_or_noncomparable');
  assert.notEqual(p.decide(o(2,{...e,sampleTick:1})).kind,'abstain');
 }
});
check('P2510 old unconsumed index cannot cross a proven generation boundary',()=>{
 for(const e of [{session:2,pairSession:2},{context:2,pairContext:2},{epoch:2,pairEpoch:2,band:5,pairBand:5}]){
  const p=decideFactory('threshold');assert.equal(p.decide(o(0,{complete:false})).kind,'abstain');
  assert.equal(p.decide(o(1,{...e,sampleTick:0})).kind,'abstain');
  const fresh=p.decide(o(2,{...e,sampleTick:1}));assert.equal(fresh.kind,'recommend');p.feedback(2,fresh.target,false);
  assert.equal(p.decide(o(3,{...e,sampleTick:1})).kind,'abstain');
 }
});
check('P2510 unseen delayed sample in same generation and first fresh sample remain valid',()=>{
 const p=decideFactory('hold');assert.equal(p.decide(o(0,{complete:false})).kind,'abstain');assert.equal(p.decide(o(1,{sampleTick:0})).kind,'hold');assert.equal(p.decide(o(2,{session:2,pairSession:2})).kind,'hold');
 const gap=decideFactory('hold');assert.equal(gap.decide(o(0)).kind,'hold');assert.equal(gap.decide(o(2,{epoch:2,pairEpoch:2,sampleTick:1})).kind,'hold');
});
assert.equal(n,15);

check('P2515 explicit external movement dates the new generation across a missing tick',()=>{
 for(const policy of ['hold','threshold','margin','persistence','smart'])for(const band of [2,5]){
  const prev=band===2?5:2;
  const now={band,pairBand:band,epoch:2,pairEpoch:2};
  for(const dated of [false,true])for(const sampleTick of [1,2]){
   const p=decideFactory(policy);
   p.decide(o(0,{band:prev,pairBand:prev,current:-60,target:-80}));
   const d=p.decide(o(2,{...now,externalChange:dated,sampleTick}));
   assert.equal(d.kind==='abstain',dated&&sampleTick===1);
   if(d.kind==='abstain')assert.notEqual(p.decide(o(3,{...now,sampleTick:2})).kind,'abstain');
  }
  const isolated=decideFactory(policy);
  assert.equal(isolated.decide(o(2,{...now,externalChange:true,sampleTick:1})).kind,'abstain');
  assert.equal(isolated.decide(o(3,{...now,externalChange:'yes'})).reason,'invalid_envelope');
 }
});
check('P2515 dated event resets persistence and preserves integrated timing',()=>{
 for(const delayed of [true,false]){
  const p=decideFactory('persistence');
  p.decide(o(0,{current:-60,target:-80}));
  const direct=[2,3,4,5].map(t=>p.decide(o(t,{band:5,pairBand:5,epoch:2,pairEpoch:2,
   externalChange:t===2,sampleTick:t-Number(delayed)})).kind);
  const s=scenario(Array.from({length:6},(_,t)=>step({proxy:{2:-55,5:-80},
   ...(t===2?{externalBand:5}:{}),observation:t===1?{complete:false}:delayed&&t>=2?{sampleTick:t-1}:{}})));
  const integrated=simulate(s,'persistence').rows.slice(2).map(r=>r.decision.kind);
  assert.deepEqual(direct,delayed?['abstain','hold','hold','recommend']:['hold','hold','recommend','hold']);
  assert.deepEqual(direct,integrated);
 }
 const p=decideFactory('persistence');
 assert.deepEqual([0,1,2,3,4].map(t=>p.decide(o(t,{externalChange:t===2})).kind),
  ['hold','hold','hold','hold','recommend']);
});
assert.equal(n,17);
