// SPDX-License-Identifier: GPL-2.0-only
import {forecastFactory,trendVeto} from './trend.mjs';
import {cases,forecastStudy,run} from './trend-study.mjs';
import {simulate,decideFactory} from './simulator.mjs';
function checks(emit){
 let n=0;const check=(name,x)=>{if(!x)throw Error(name);n++;emit("Z PASS "+name)};
 const r=run(),ss=cases(),eq=(a,b)=>JSON.stringify(a)===JSON.stringify(b);
 check("14 forecasts and 28 policy paths",r.forecasts.length===14&&r.policies.length===28&&ss.every(x=>x.steps.length===48));
 check("deterministic",eq(r,run()));
 // Require every detail to exist before evaluating universal predicates.
 const exactTicks=(rows,len)=>Array.isArray(rows)&&rows.length===len&&Array.from(rows).every((row,i)=>row&&row.tick===i);
 check("P2511 forecast details exact ordered ticks",r.forecasts.every(x=>x.opportunities===48&&exactTicks(x.records,48)));
 check("P2511 policy details exact ordered ticks",r.policies.every(x=>x.metrics.steps===48&&exactTicks(x.rows,48)));
 // Validate both numbers and passive flags before censoring or coercive arithmetic.
 const passive=x=>x?.action===false&&x.authority===false;
 const proxy=v=>Number.isFinite(v)&&v>=-127&&v<0;
 const pair=p=>p===null||!!p&&typeof p==="object"&&!Array.isArray(p)&&Object.keys(p).length===2&&
  Object.hasOwn(p,"current")&&Object.hasOwn(p,"target")&&proxy(p.current)&&proxy(p.target);
 check("P2517 typed forecast details before censoring",r.forecasts.every(x=>passive(x)&&x.records.every(y=>
  passive(y)&&pair(y.baseline)&&pair(y.trend)&&typeof y.reason==="string"&&y.reason.length>0)));
 check("P2517 explicit passive decision flags",r.policies.every(x=>passive(x)&&x.rows.every(y=>
  passive(y.decision)&&typeof y.decision.reason==="string"&&y.decision.reason.length>0)));
 // This bound belongs to the pinned three-tick model, outside the JSON schema.
 const fitsModel=(base,trend)=>trend===null||base!==null&&
  ["current","target"].every(k=>trend[k]>=base[k]-12&&trend[k]<=base[k]+12);
 const base={current:-64,target:-60};
 check("P2518 three-tick model bound on issued and censored predictions",
  fitsModel(base,{current:-52,target:-72})&&!fitsModel(base,{current:-1,target:-60})&&
  r.forecasts.every(x=>x.records.every(row=>fitsModel(row.baseline,row.trend))));
 const fraction={current:-52.4,target:-63.6};
 check("P2522 fractional model bounds inclusive without tolerance",
  fitsModel(fraction,{current:-64.4,target:-51.6})&&fitsModel(fraction,{current:-40.4,target:-75.6})&&
  !fitsModel(fraction,{current:-64.4001,target:-51.6})&&!fitsModel(fraction,{current:-40.3999,target:-75.6}));
 // Independently reduce each published trajectory's actual details and truth.
 const sameFields=(a,b)=>Object.keys(a).length===Object.keys(b).length&&Object.keys(a).every(k=>a[k]===b[k]);
 const counters=()=>({issued:0,abstained:0,censored:0,scored:0,currentAE:0,targetAE:0,gapAE:0,tp:0,fp:0,tn:0,fn:0});
 const positive=p=>p.target>=-67&&p.target-p.current>=8;
 function forecastReduction(x,s){
  const a=counters(),b=counters(),c=counters();let generation=0;
  const boundaries=s.steps.map(z=>{if(z.restart===true||z.contextChange===true)generation++;return generation});
  for(const row of x.records){
   if(row.horizon!==3||row.trend&&!row.baseline)return false;
   const due=row.tick+3;
   const add=(m,p)=>{
    if(!p){m.abstained++;return}
    m.issued++;
    if(due>=s.steps.length||boundaries[due]!==boundaries[row.tick]){m.censored++;return}
    const truth={current:s.steps[due].truth[s.initialBand],target:s.steps[due].truth[s.initialBand===2?5:2]};
    m.scored++;m.currentAE+=Math.abs(p.current-truth.current);m.targetAE+=Math.abs(p.target-truth.target);
    m.gapAE+=Math.abs((p.target-p.current)-(truth.target-truth.current));
    const k=positive(p)?(positive(truth)?"tp":"fp"):(positive(truth)?"fn":"tn");m[k]++;
   };
   add(a,row.baseline);add(b,row.trend);add(c,row.trend?row.baseline:null);
  }
  return sameFields(a,x.lastValue)&&sameFields(b,x.trend)&&sameFields(c,x.pairedBaseline);
 }
 function policyReduction(x,s){
  const m={steps:0,eligible:0,abstain:0,hold:0,recommend:0,accepted:0,refused:0,externalMoves:0,roundtrips10s:0,regretUtilitySeconds:0,badIntervals:0,suboptimalIntervals:0,falsePositiveRecommendations:0,opportunities:0,eligibleOpportunities:0,eligibleMissedOpportunities:0,recommendationAdvantageSum:0};
  if(x.policy==="trend_veto")m.vetoes=0;
  let band=s.initialBand,lastSwitch=null,session=1,context=1,epoch=1;
  for(const row of x.rows){
   const tick=row.tick,z=s.steps[tick],d=row.decision;
   if(z.restart===true){session++;context=1;epoch=1;lastSwitch=null}
   if(z.contextChange===true){context++;epoch++;lastSwitch=null}
   const external=z.externalBand!==undefined&&z.externalBand!==band;
   if(external){band=z.externalBand;epoch++;m.externalMoves++;lastSwitch=null}
   if(row.before!==band||row.externalChange!==external||row.session!==session||row.context!==context||!["abstain","hold","recommend"].includes(d.kind))return false;
   const other=band===2?5:2,adv=z.utility[other]-z.utility[band];
   m.steps++;m[d.kind]++;if(d.kind!=="abstain")m.eligible++;
   if(adv>=20){m.opportunities++;if(d.kind!=="abstain"){m.eligibleOpportunities++;if(d.kind!=="recommend")m.eligibleMissedOpportunities++}}
   let outcome="none";
   if(d.kind==="recommend"){
    if(d.target!==other)return false;
    if(adv<10)m.falsePositiveRecommendations++;m.recommendationAdvantageSum+=adv;
    if(z.accept){const before=band;band=other;epoch++;m.accepted++;outcome="modeled_accept";
     if(lastSwitch&&tick-lastSwitch.tick<=10&&lastSwitch.from===band&&lastSwitch.to===before)m.roundtrips10s++;
     lastSwitch={tick,from:before,to:band};
    }else{m.refused++;outcome="modeled_refusal"}
   }else if(d.target!==null)return false;
   if(d.reason==="forecast_veto"){if(x.policy!=="trend_veto"||d.kind!=="hold")return false;m.vetoes++}
   if(row.band!==band||row.outcome!==outcome||row.epoch!==epoch)return false;
   const utility=z.utility[band],regret=Math.max(z.utility[2],z.utility[5])-utility;
   m.regretUtilitySeconds+=regret;m.badIntervals+=Number(utility<40);m.suboptimalIntervals+=Number(regret>=20);
  }
  return sameFields(m,x.metrics);
 }
 check("P2511 independent forecast detail reductions",r.forecasts.every(x=>forecastReduction(x,ss.find(s=>s.name===x.scenario))));
 check("P2511 independent policy detail reductions",r.policies.every(x=>policyReduction(x,ss.find(s=>s.name===x.scenario))));
 // Reconstruct fixed-association forecasts from the input trajectory, not from
 // emitted pairs. Censoring is confined to scoring, never detail verification.
 function exactForecast(x,s){
  const history=[];const band=s.initialBand,other=band===2?5:2;
  for(const row of x.records){
   const t=row.tick,z=s.steps[t],fault=z.observation??{};
   if(z.restart===true||z.contextChange===true)history.length=0;
   const values={current:z.proxy[band],target:z.proxy[other]};
   const usable=(!Object.hasOwn(fault,"sampleTick")||fault.sampleTick===t)&&
    (!Object.hasOwn(fault,"complete")||fault.complete===true)&&Object.values(values).every(proxy);
   // The preregistered fixed-association scenarios use only these fault keys.
   if(Object.keys(fault).some(k=>!["sampleTick","complete"].includes(k)))return false;
   let reason="invalid_or_not_fresh_pair",baseline=null,trend=null;
   if(!usable)history.length=0;
   else{
    baseline=values;history.push(values);if(history.length>4)history.shift();
    reason="insufficient_consecutive_pairs";
    if(history.length===4){
     const predicted={};
     for(const k of ["current","target"]){
      const [a,b,c]=history.slice(1).map((v,i)=>v[k]-history[i][k]);
      const mid=[a,b,c].sort((l,r)=>l-r)[1];
      if(Math.max(a,b,c)-mid<=3&&mid-Math.min(a,b,c)<=3){
       const value=values[k]+3*(mid>4?4:mid< -4?-4:mid);
       if(proxy(value))predicted[k]=value;
      }
     }
     if(Object.keys(predicted).length===2){reason="heuristic_trend";trend=predicted}
     else reason="unstable_or_out_of_range";
    }
   }
   if(row.reason!==reason||!eq(row.baseline,baseline)||!eq(row.trend,trend))return false;
  }
  return true;
 }
 check("P2522 independent exact issued and censored forecast details",r.forecasts.every(x=>exactForecast(x,ss.find(s=>s.name===x.scenario))));
 // Reconstruct Smart eligibility, timer, persistence and veto from the
 // scenario and the trajectory's association, not from the published reason.
 function policyReasons(x,s){
  let band=s.initialBand,session=1,context=1,epoch=1,until=-1,streak=0,lastQualified=-1,lastSample=-1,previous=null;
  const samples=[],fresh=[];
  for(const row of x.rows){
   const t=row.tick,z=s.steps[t],fault=z.observation??{};
   if(Object.keys(fault).some(k=>!["sampleTick","complete"].includes(k)))return false;
   if(z.restart===true){session++;context=1;epoch=1;until=-1}
   if(z.contextChange===true){context++;epoch++}
   const moved=z.externalBand!==undefined&&z.externalBand!==band;
   if(moved){band=z.externalBand;epoch++;until=Math.max(until,t+5)}
   const generation=[session,context,epoch,band].join("/");
   if(generation!==previous||moved){streak=0;lastQualified=-1;fresh.length=0}
   previous=generation;
   const alt=band===2?5:2,values={current:z.proxy[band],target:z.proxy[alt]};
   samples.push({generation,values});
   const at=Object.hasOwn(fault,"sampleTick")?fault.sampleTick:t,source=samples[at];
   const complete=!!source&&source.generation===generation&&(!Object.hasOwn(fault,"complete")||fault.complete===true)&&Object.values(source.values).every(proxy);
   let forecastNegative=false;
   if(complete&&at===t){
    fresh.push(values);if(fresh.length>4)fresh.shift();
    if(fresh.length===4){
     const result={};
     for(const k of ["current","target"]){
      const diffs=fresh.slice(1).map((q,i)=>q[k]-fresh[i][k]).sort((a,b)=>a-b);
      if(diffs[2]-diffs[1]<=3&&diffs[1]-diffs[0]<=3){
       const v=values[k]+3*Math.max(-4,Math.min(4,diffs[1]));
       if(proxy(v))result[k]=v;
      }
     }
     forecastNegative=Object.keys(result).length===2&&!positive(result);
    }
   }else fresh.length=0;
   let kind="abstain",reason="missing_stale_repeated_or_noncomparable";
   if(complete&&Number.isInteger(at)&&at>=0&&at<=t&&t-at<=1&&at>lastSample&&(!moved||at===t)){
    lastSample=at;kind="hold";const p=source.values;
    if(!positive(p)){reason="threshold_or_margin_not_met";streak=0;lastQualified=-1}
    else{
     if(at!==lastQualified+1)streak=0;
     lastQualified=at;streak++;
     if(t<until){reason="cooldown_or_backoff";streak=0;lastQualified=-1}
     else if(streak<3)reason="persistence_not_met";
     else{
      streak=0;lastQualified=-1;
      if(x.policy==="trend_veto"&&forecastNegative)reason="forecast_veto";
      else{
       kind="recommend";reason="synthetic_condition_met";until=t+(z.accept?5:8);
       if(z.accept){band=alt;epoch++}
      }
     }
    }
   }else{streak=0;lastQualified=-1}
   if(row.decision.kind!==kind||row.decision.reason!==reason)return false;
  }
  return true;
 }
 check("P2522 compatible policy decision reasons",r.policies.every(x=>policyReasons(x,ss.find(s=>s.name===x.scenario))));
 check("forecast denominator and confusion conservation",r.forecasts.every(x=>[x.lastValue,x.trend,x.pairedBaseline].every(m=>m.issued+m.abstained===x.opportunities&&m.issued===m.scored+m.censored&&m.tp+m.fp+m.tn+m.fn===m.scored)&&x.trend.scored===x.pairedBaseline.scored));
 check("forecast no action or authority",r.forecasts.every(x=>!x.action&&!x.authority&&x.records.every(y=>!y.action&&!y.authority)));
 check("policy conservation and no actions",r.policies.every(x=>{const m=x.metrics;return !x.action&&!x.authority&&m.steps===m.abstain+m.hold+m.recommend&&m.recommend===m.accepted+m.refused&&x.rows.every(y=>!y.decision.action&&!y.decision.authority&&(y.before!==y.band)===(y.outcome==="modeled_accept"))}));
 const expectedNames=["linear","stationary","curved","abrupt","sparse","provenance","asymmetric"].flatMap(f=>[2311,9283].map(seed=>[f+"_"+seed,f]));
 check("P25 exact forecast scenario and family membership",eq(r.forecasts.map(x=>[x.scenario,x.family]).sort(),expectedNames.sort())&&eq(ss.map(x=>[x.name,x.family]).sort(),expectedNames.sort()));
 check("linear trend improves paired error",r.forecasts.filter(x=>x.family==="linear").length===2&&r.forecasts.filter(x=>x.family==="linear").every(x=>x.trend.currentAE+x.trend.targetAE<x.pairedBaseline.currentAE+x.pairedBaseline.targetAE));
 check("noise or abrupt reversal adverse case retained",r.forecasts.some(x=>["stationary","abrupt","curved"].includes(x.family)&&x.trend.currentAE+x.trend.targetAE>x.pairedBaseline.currentAE+x.pairedBaseline.targetAE));
 check("sparse coverage reduced",r.forecasts.filter(x=>x.family==="sparse").every(x=>x.trend.issued<x.lastValue.issued));
 check("boundaries censor more than end of trace",r.forecasts.filter(x=>x.family==="provenance").every(x=>x.lastValue.censored>3));
 check("forecast unaffected by changed oracle or acceptance",ss.every(s=>eq(forecastStudy(s),forecastStudy({...s,steps:s.steps.map(x=>({...x,utility:{2:100,5:0},accept:!x.accept}))}))));
 check("forecast prefix unaffected by future",ss.every(s=>eq(forecastStudy({...s,steps:s.steps.slice(0,24)}).records,forecastStudy({...s,steps:s.steps.map((x,i)=>i<24?x:{...x,truth:{2:-50,5:-90},proxy:{2:-50,5:-90}})}).records.slice(0,24))));
 check("trend policy oracle metamorphic",ss.every(s=>eq(simulate(s,"smart",undefined,"trend_veto").rows,simulate({...s,steps:s.steps.map(x=>({...x,utility:{2:x.utility[5],5:x.utility[2]}}))},"smart",undefined,"trend_veto").rows)));
 check("trend policy future metamorphic",ss.every(s=>eq(simulate({...s,steps:s.steps.slice(0,24)},"smart",undefined,"trend_veto").rows,simulate({...s,steps:s.steps.map((x,i)=>i<24?x:{...x,proxy:{2:-50,5:-90},utility:{2:100,5:0},accept:false})},"smart",undefined,"trend_veto").rows.slice(0,24))));
 check("veto count and no feedback/transfer",r.policies.filter(x=>x.policy==="trend_veto").every(x=>x.metrics.vetoes===x.rows.filter(y=>y.decision.reason==="forecast_veto").length&&x.rows.filter(y=>y.decision.reason==="forecast_veto").every(y=>y.outcome==="none"&&y.before===y.band)));
 const o=(tick,extra={})=>({kind:"synthetic_comparable_pair",client:"a",tick,session:1,context:1,epoch:1,band:2,complete:true,ambiguous:false,pairSession:1,pairContext:1,pairEpoch:1,pairBand:2,sampleTick:tick,current:-70-tick,target:-65+tick,...extra});
 check("P2522 optional dated move flag shared by forecast and policy",(()=>{
  for(const value of [null,0,1,"true",{},[],undefined]){
   const q=o(0,{externalChange:value});
   if(forecastFactory()(q).reason!=="invalid_envelope"||decideFactory("smart").decide(q).reason!=="invalid_envelope")return false;
  }
  for(const q of [o(0),o(0,{externalChange:false}),o(0,{externalChange:true})]){
   if(!forecastFactory()(q).baseline||decideFactory("smart").decide(q).kind==="abstain")return false;
  }
  return true;
 })());
 let f=forecastFactory();[0,1,2].forEach(t=>f(o(t)));let x=f(o(3));
 check("exact linear forecast and horizon",x.trend.current===-76&&x.trend.target===-59&&x.horizon===3);
 const fences=[{sampleTick:2},{complete:false},{ambiguous:true},{kind:"p1_uncalibrated"},{pairEpoch:2},{target:null},{client:"b"},{context:2,pairContext:2},{epoch:2,pairEpoch:2},{session:2,pairSession:2},{band:5}];
 check("all provenance and missing fences reset history",fences.every(e=>{let f=forecastFactory();[0,1,2].forEach(t=>f(o(t)));return f(o(3,e)).trend===null}));
 f=forecastFactory();[0,1,2].forEach(t=>f(o(t)));check("gap reset",f(o(4)).trend===null);
 f=forecastFactory();[0,1,2].forEach(t=>f(o(t)));check("duplicate tick clears history",f(o(2)).baseline===null&&f(o(3)).trend===null);
 f=forecastFactory();f(o(0,{session:2,pairSession:2}));check("older session rejected",f(o(1)).baseline===null);
 f=forecastFactory();[0,1,2].forEach(t=>f(o(t)));check("unstable trend withheld",f(o(3,{current:-100})).trend===null);
 f=forecastFactory();[0,1,2].forEach(t=>f(o(t,{current:-115-4*t})));check("out of range forecast withheld",f(o(3,{current:-127})).trend===null);
 check("unavailable forecast falls back on reference",(()=>{const s=ss[0],z={...s,steps:s.steps.map((x,i)=>({...x,observation:i%4===3?{complete:false}:{}}))};return eq(simulate(z,"smart").rows,simulate(z,"smart",undefined,"trend_veto").rows)})());
 check("realized truth mutation changes scores not forecasts",(()=>{const s=ss[0],a=forecastStudy(s),b=forecastStudy({...s,steps:s.steps.map(x=>({...x,truth:{2:-100,5:-100}}))});return eq(a.records,b.records)&&!eq(a.lastValue,b.lastValue)})());
 check("veto gate only negative predicted pair",trendVeto({trend:{current:-70,target:-68}})&&!trendVeto({trend:{current:-80,target:-60}})&&!trendVeto({trend:null}));
 // Supplemental positive control, not part of preregistered family statistics.
 const control={name:"veto_positive_control",initialBand:2,steps:Array.from({length:7},(_,t)=>({proxy:{2:-64-5*t,5:-59-2*t},utility:{2:70,5:50},accept:true}))};
 const ref=simulate(control,"smart"),veto=simulate(control,"smart",undefined,"trend_veto");
 check("positive closed-loop veto exercised",ref.rows[3].decision.kind==="recommend"&&ref.rows[3].outcome==="modeled_accept"&&veto.rows[3].decision.reason==="forecast_veto"&&veto.rows[3].outcome==="none"&&veto.rows[3].band===2&&veto.metrics.vetoes===1);
 check("veto does not create synthetic refusal",veto.metrics.refused===0&&veto.metrics.accepted===0);
 let mutable=forecastFactory();const first=mutable(o(0));first.baseline.current=-1;[1,2].forEach(t=>mutable(o(t)));check("caller mutation cannot change forecast history",mutable(o(3)).trend.current===-76);
 const exact={name:"score_control",family:"control",initialBand:2,steps:Array.from({length:7},(_,t)=>({proxy:{2:-70-t,5:-65+t},truth:{2:-70-t,5:-65+t},utility:{2:50,5:50},accept:true}))};
 const scored=forecastStudy(exact);
 check("exact horizon scoring and right censor",scored.trend.issued===4&&scored.trend.scored===1&&scored.trend.censored===3&&scored.trend.currentAE===0&&scored.trend.targetAE===0&&scored.pairedBaseline.currentAE===3&&scored.pairedBaseline.targetAE===3&&scored.pairedBaseline.gapAE===6);
 emit("P23 VETO CONTROL "+JSON.stringify({reference:ref.metrics,variant:veto.metrics}));
 return {n,r};
}
const {n,r}=checks(console.log);if(n!==40)throw Error('count '+n);
for(const {records,...x} of r.forecasts)console.log('P23 FORECAST '+JSON.stringify(x));
for(const {rows,...x} of r.policies)console.log('P23 POLICY '+JSON.stringify(x));
