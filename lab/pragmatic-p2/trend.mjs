// SPDX-License-Identifier: GPL-2.0-only
// Synthetic-only causal forecast; no real RF or authority.
function validInt(v,min,max){return Number.isInteger(v)&&v>=min&&v<=max}

function validProxy(v){return Number.isFinite(v)&&v>=-127&&v<0}

function forecastFactory(){
 let last=-1,client=null,session=null,context=null,epoch=null,band=null,window=[];
 const out=(reason,baseline=null,trend=null)=>({reason,baseline,trend,horizon:3,action:false,authority:false});
 const clear=()=>{window=[]};
 return o=>{
  if(!o||!validInt(o.tick,0,119)||typeof o.client!=="string"||!o.client||o.client.length>32||!validInt(o.session,1,120)||!validInt(o.context,1,120)||!validInt(o.epoch,1,240)||![2,5].includes(o.band)){clear();return out("invalid_envelope")}
  if(client!==null&&o.client!==client){clear();return out("wrong_client")}
  client=o.client;
  if(o.tick<=last){clear();return out("repeated_or_reversed_tick")}
  if(session!==null&&(o.session<session||(o.session===session&&(o.context<context||o.epoch<epoch)))){last=o.tick;clear();return out("older_provenance")}
  if(o.tick!==last+1||o.session!==session||o.context!==context||o.epoch!==epoch||o.band!==band||o.externalChange===true)clear();
  last=o.tick;session=o.session;context=o.context;epoch=o.epoch;band=o.band;
  if(o.kind!=="synthetic_comparable_pair"||o.complete!==true||o.ambiguous!==false||o.pairSession!==session||o.pairContext!==context||o.pairEpoch!==epoch||o.sampleTick!==o.tick||!validProxy(o.current)||!validProxy(o.target)){clear();return out("invalid_or_not_fresh_pair")}
  const baseline={current:o.current,target:o.target};window.push({...baseline});window=window.slice(-4);
  if(window.length!==4)return out("insufficient_consecutive_pairs",baseline);
  const predict=k=>{
   const differences=window.slice(1).map((v,i)=>v[k]-window[i][k]);
   const median=[...differences].sort((a,b)=>a-b)[1];
   if(differences.some(x=>Math.abs(x-median)>3))return null;
   const value=baseline[k]+3*Math.max(-4,Math.min(4,median));
   return validProxy(value)?value:null;
  };
  const current=predict("current"),target=predict("target");
  return current===null||target===null?out("unstable_or_out_of_range",baseline):out("heuristic_trend",{...baseline},{current,target});
 };
}

function positive(pair){return pair.target>=-67&&pair.target-pair.current>=8}

function trendVeto(f){return f?.trend!==null&&f?.trend!==undefined&&!positive(f.trend)}
export {forecastFactory,positive,trendVeto};
