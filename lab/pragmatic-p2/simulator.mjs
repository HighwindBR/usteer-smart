// SPDX-License-Identifier: GPL-2.0-only
// Pure offline synthetic simulator: no RF, production queries or actual action.
import {forecastFactory,trendVeto} from './trend.mjs';
const policies=["hold","threshold","margin","persistence","smart"];
function validBand(b){return b===2||b===5}

function other(b){return b===2?5:2}

function int(v,min,max){return Number.isInteger(v)&&v>=min&&v<=max}

function proxy(v){return Number.isFinite(v)&&v>=-127&&v<0}

const reference=Object.freeze({margin:8,persistence:3,cooldown:5,backoff:8});
function configFor(name,c){
 if(c===undefined)return reference;
 if(name!=="smart"||!c||typeof c!=="object"||Array.isArray(c)||Object.keys(c).length!==4||!int(c.margin,4,12)||!int(c.persistence,1,5)||!int(c.cooldown,0,10)||!int(c.backoff,0,16))throw Error("invalid config");
 return {...c};
}
function decideFactory(name,config){
 const cfg=configFor(name,config);
 if(!policies.includes(name))throw Error("policy");
 let session=null,context=null,epoch=null,lastTick=-1,lastSample=-1,streak=0,lastQualified=-1,until=-1,client=null,pending=null;
 const output=(kind,reason,target=null)=>({kind,reason,target,action:false,authority:false});
 const clear=()=>{streak=0;lastQualified=-1};
 const decide=o=>{
  if(!o||!int(o.tick,0,119)||typeof o.client!=="string"||!o.client||o.client.length>32||!int(o.session,1,120)||!int(o.context,1,120)||!int(o.epoch,1,240)||!validBand(o.band)){clear();pending=null;return output("abstain","invalid_envelope")}
  if(client!==null&&client!==o.client){clear();pending=null;return output("abstain","wrong_client")}
  client=o.client;
  if(o.tick<=lastTick){clear();pending=null;return output("abstain","repeated_or_reversed_tick")}
  if(session!==null&&(o.session<session||(o.session===session&&(o.context<context||o.epoch<epoch)))){clear();pending=null;lastTick=o.tick;return output("abstain","older_provenance")}
  if(o.tick!==lastTick+1)clear();
  if(o.session!==session){session=o.session;until=-1;lastSample=-1;clear()}
  if(o.context!==context||o.epoch!==epoch){context=o.context;epoch=o.epoch;clear();lastSample=-1}
  lastTick=o.tick;pending=null;
  if(o.externalChange===true&&name==="smart")until=Math.max(until,o.tick+cfg.cooldown);
  if(o.kind!=="synthetic_comparable_pair"||o.complete!==true||o.ambiguous!==false||o.pairSession!==session||o.pairContext!==context||o.pairEpoch!==epoch||!int(o.sampleTick,0,o.tick)||o.tick-o.sampleTick>1||o.sampleTick<=lastSample||!proxy(o.current)||!proxy(o.target)){clear();return output("abstain","missing_stale_repeated_or_noncomparable")}
  lastSample=o.sampleTick;
  const gain=o.target-o.current,qualified=name==="threshold"?o.current<=-70&&o.target>=-67&&gain>0:o.target>=-67&&gain>=(name==="smart"?cfg.margin:8);
  if(name==="hold"){clear();return output("hold","reference_hold")}
  if(!qualified){clear();return output("hold","threshold_or_margin_not_met")}
  if(o.sampleTick!==lastQualified+1)streak=0;
  lastQualified=o.sampleTick;streak++;
  if(name==="smart"&&o.tick<until){clear();return output("hold","cooldown_or_backoff")}
  if((name==="persistence"||name==="smart")&&streak<(name==="smart"?cfg.persistence:3))return output("hold","persistence_not_met");
  pending={tick:o.tick,target:other(o.band)};clear();return output("recommend","synthetic_condition_met",pending.target);
 };
 const feedback=(tick,target,accepted)=>{
  if(!pending||pending.tick!==tick||pending.target!==target||typeof accepted!=="boolean")throw Error("unmatched synthetic feedback");
  pending=null;
  if(name==="smart")until=tick+(accepted?cfg.cooldown:cfg.backoff);
 };
 const discard=(tick,target)=>{if(!pending||pending.tick!==tick||pending.target!==target)throw Error('unmatched discarded candidate');pending=null};
 return {decide,feedback,discard};
}

const faultKeys=new Set(["kind","complete","ambiguous","sampleTick","pairSession","pairContext","pairEpoch"]);
function validateScenario(s){
 if(!s||typeof s.name!=="string"||!validBand(s.initialBand)||!Array.isArray(s.steps)||s.steps.length<1||s.steps.length>120)throw Error("scenario shape");
 for(const x of s.steps){
  if(x?.observation!==undefined&&(!x.observation||typeof x.observation!=="object"||Array.isArray(x.observation)||Object.keys(x.observation).some(k=>!faultKeys.has(k))))throw Error("observation fault shape");
  if(!x||!x.proxy||!x.utility||![2,5].every(b=>(x.proxy[b]===null||proxy(x.proxy[b]))&&int(x.utility[b],0,100))||typeof x.accept!=="boolean"||(x.externalBand!==undefined&&!validBand(x.externalBand)))throw Error("scenario value");
 }
}

function simulate(s,name,config,variant){
 if(variant!==undefined&&(variant!=="trend_veto"||name!=="smart"))throw Error('variant');
 const forecast=variant===undefined?null:forecastFactory();
 validateScenario(s);const p=decideFactory(name,config);let band=s.initialBand,session=1,context=1,epoch=1,lastSwitch=null;const rows=[],samples=[];
 const m={steps:0,eligible:0,abstain:0,hold:0,recommend:0,accepted:0,refused:0,externalMoves:0,roundtrips10s:0,regretUtilitySeconds:0,badIntervals:0,suboptimalIntervals:0,falsePositiveRecommendations:0,opportunities:0,eligibleOpportunities:0,eligibleMissedOpportunities:0,recommendationAdvantageSum:0};
 for(let tick=0;tick<s.steps.length;tick++){
  const x=s.steps[tick];let externalChange=false;
  if(x.restart===true){session++;context=1;epoch=1;lastSwitch=null}
  if(x.contextChange===true){context++;epoch++;lastSwitch=null}
  if(x.externalBand!==undefined&&x.externalBand!==band){band=x.externalBand;epoch++;externalChange=true;m.externalMoves++;lastSwitch=null}
  const before=band,alt=other(band),adv=x.utility[alt]-x.utility[band];
  const fresh={pairSession:session,pairContext:context,pairEpoch:epoch,current:x.proxy[band],target:x.proxy[alt]};
  samples.push(fresh);
  const sampleTick=x.observation?.sampleTick??tick;
  const sample=int(sampleTick,0,tick)?samples[sampleTick]:null;
  // Delayed observations retain their original generation context and values.
  const o={kind:"synthetic_comparable_pair",client:"synthetic_local_client",tick,session,context,epoch,band,externalChange,complete:true,ambiguous:false,...sample,sampleTick,...x.observation};
  const prediction=forecast?forecast(o):null;
  let d=p.decide(o);
  if(forecast&&d.kind==='recommend'&&trendVeto(prediction)){p.discard(tick,d.target);d={kind:'hold',reason:'forecast_veto',target:null,action:false,authority:false};m.vetoes=(m.vetoes??0)+1}
  m.steps++;m[d.kind]++;
  if(d.kind!=="abstain")m.eligible++;
  if(adv>=20){m.opportunities++;if(d.kind!=="abstain"){m.eligibleOpportunities++;if(d.kind!=="recommend")m.eligibleMissedOpportunities++}}
  let outcome="none";
  if(d.kind==="recommend"){
   if(d.target!==alt)throw Error("invalid modeled target");
   if(adv<10)m.falsePositiveRecommendations++;
   m.recommendationAdvantageSum+=adv;
   p.feedback(tick,alt,x.accept);
   if(x.accept){band=alt;epoch++;m.accepted++;outcome="modeled_accept";if(lastSwitch&&tick-lastSwitch.tick<=10&&lastSwitch.from===band&&lastSwitch.to===before)m.roundtrips10s++;lastSwitch={tick,from:before,to:band}}
   else{m.refused++;outcome="modeled_refusal"}
  }
  const u=x.utility[band],gap=Math.max(x.utility[2],x.utility[5])-u;
  m.regretUtilitySeconds+=gap;m.badIntervals+=Number(u<40);m.suboptimalIntervals+=Number(gap>=20);
  rows.push({tick,before,band,decision:d,outcome,externalChange,session,context,epoch});
 }
 if(forecast)m.vetoes=m.vetoes??0;
 return {scenario:s.name,policy:variant??name,metrics:m,rows,action:false,authority:false,scope:"synthetic_counterfactual"};
}

function scenarios(){
 const step=(a,b,u2,u5,extra={})=>({proxy:{2:a,5:b},utility:{2:u2,5:u5},accept:true,...extra});
 const series=(name,initialBand,steps)=>({name,initialBand,steps});
 const repeat=(n,x)=>Array.from({length:n},()=>({...x,proxy:{...x.proxy},utility:{...x.utility}}));
 return [
 series("stationary_strong",5,repeat(16,step(-65,-53,70,90))),
 series("threshold_jitter_equal_utility",2,Array.from({length:16},(_,i)=>i%2?step(-62,-72,75,75):step(-72,-62,75,75))),
 series("persistent_degradation",2,[...repeat(4,step(-60,-65,85,75)),...repeat(16,step(-80,-58,20,90))]),
 series("moderate_proxy_gain",2,repeat(16,step(-68,-58,45,85))),
 series("brief_excursion",2,[...repeat(4,step(-60,-65,85,70)),step(-79,-58,25,90),step(-60,-76,85,25),...repeat(12,step(-60,-74,85,40))]),
 series("missing_ambiguous_stale",2,Array.from({length:16},(_,i)=>step(-80,i%4===0?null:-58,20,90,{observation:i%4===1?{ambiguous:true}:i%4===2?{sampleTick:Math.max(0,i-2)}:i%4===3?{kind:"p1_uncalibrated"}:{}}))),
 series("repeated_sample",2,Array.from({length:12},(_,i)=>step(-80,-58,20,90,{observation:{sampleTick:Math.max(0,i-i%2)}}))),
 series("client_refuses",2,repeat(24,step(-80,-58,20,90,{accept:false}))),
 series("client_accepts",2,repeat(24,step(-80,-58,20,90))),
 series("restart_context_external",2,Array.from({length:18},(_,i)=>step(-80,-58,20,90,i===2?{restart:true}:i===4?{contextChange:true}:i===7?{externalBand:2}:{}))),
 series("asymmetric_utility_negative_control",2,repeat(16,step(-79,-55,90,25))),
 series("both_weak",2,repeat(16,step(-82,-75,35,30))),
 ];
}
export {policies,decideFactory,simulate,scenarios,reference};
