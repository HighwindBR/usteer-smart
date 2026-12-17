// SPDX-License-Identifier: GPL-2.0-only
// Shared laboratory contract; provenance is model-internal, not real RF attestation.
const MAX_TICKS=120;
// At most one restart, one context change, one external move and one modeled
// acceptance per tick. Restart resets context/epoch; epoch may increase by 3.
const LIMITS=Object.freeze({tick:MAX_TICKS-1,session:1+MAX_TICKS,context:1+MAX_TICKS,epoch:1+3*MAX_TICKS});
const int=(v,min,max)=>Number.isInteger(v)&&v>=min&&v<=max;
const proxy=v=>Number.isFinite(v)&&v>=-127&&v<0;
const validBand=b=>b===2||b===5;
const other=b=>b===2?5:2;
const record=x=>x!==null&&typeof x==="object"&&!Array.isArray(x);
const faultKeys=new Set(["kind","complete","ambiguous","sampleTick","pairSession","pairContext","pairEpoch","pairBand"]);
const generationFields=["pairSession","pairContext","pairEpoch","pairBand"];
function validEnvelope(o){
 return record(o)&&int(o.tick,0,LIMITS.tick)&&typeof o.client==="string"&&o.client.length>0&&o.client.length<=32&&int(o.session,1,LIMITS.session)&&int(o.context,1,LIMITS.context)&&int(o.epoch,1,LIMITS.epoch)&&validBand(o.band)&&(!Object.hasOwn(o,"externalChange")||typeof o.externalChange==="boolean");
}
function validPair(o,maxLag){
 return o.kind==="synthetic_comparable_pair"&&o.complete===true&&o.ambiguous===false&&o.pairSession===o.session&&o.pairContext===o.context&&o.pairEpoch===o.epoch&&o.pairBand===o.band&&int(o.sampleTick,0,o.tick)&&o.tick-o.sampleTick<=maxLag&&proxy(o.current)&&proxy(o.target);
}
function validateScenario(s,{fixedAssociation=false}={}){
 if(!record(s)||typeof s.name!=="string"||!s.name||!validBand(s.initialBand)||!Array.isArray(s.steps)||s.steps.length<1||s.steps.length>MAX_TICKS)throw Error("scenario shape");
 for(const x of s.steps){
  if(!record(x))throw Error("scenario value");
  if(x.observation!==undefined&&(!record(x.observation)||Object.keys(x.observation).some(k=>!faultKeys.has(k))))throw Error("observation fault shape");
  if(!record(x.proxy)||!record(x.utility)||![2,5].every(b=>(x.proxy[b]===null||proxy(x.proxy[b]))&&int(x.utility[b],0,100))||typeof x.accept!=="boolean"||(x.externalBand!==undefined&&!validBand(x.externalBand))||["restart","contextChange"].some(k=>x[k]!==undefined&&typeof x[k]!=="boolean"))throw Error("scenario value");
  if(fixedAssociation){
   if(x.externalBand!==undefined&&x.externalBand!==s.initialBand)throw Error("fixed association study");
   if(!record(x.truth)||![2,5].every(b=>proxy(x.truth[b])))throw Error("invalid synthetic truth");
  }
 }
}
function makeSample(x,{session,context,epoch,band}){
 return {pairSession:session,pairContext:context,pairEpoch:epoch,pairBand:band,current:x.proxy[band],target:x.proxy[other(band)]};
}
function makeObservation(samples,fault,env){
 // No untrusted spread over values or original generation. Explicit null/invalid
 // sampleTick is a fault, not a request for the current sample.
 const f=fault??{},sampleTick=Object.hasOwn(f,"sampleTick")?f.sampleTick:env.tick;
 const sample=int(sampleTick,0,env.tick)?samples[sampleTick]:null;
 const originMatches=!!sample&&sample.pairSession===env.session&&sample.pairContext===env.context&&sample.pairEpoch===env.epoch&&sample.pairBand===env.band;
 const noRelabel=!!sample&&generationFields.every(k=>!Object.hasOwn(f,k)||f[k]===sample[k]);
 return {...env,...sample,sampleTick,kind:Object.hasOwn(f,"kind")?f.kind:"synthetic_comparable_pair",complete:originMatches&&noRelabel&&(!Object.hasOwn(f,"complete")||f.complete===true),ambiguous:Object.hasOwn(f,"ambiguous")?f.ambiguous:false};
}
export {MAX_TICKS,LIMITS,int,proxy,validBand,other,validEnvelope,validPair,validateScenario,makeSample,makeObservation};
