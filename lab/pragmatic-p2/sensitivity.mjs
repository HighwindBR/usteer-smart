// SPDX-License-Identifier: GPL-2.0-only
import {simulate} from './simulator.mjs';
function grid(){
 const out=[];
 for(const margin of [4,8,12])for(const persistence of [1,3,5])for(const cooldown of [0,5,10])for(const backoff of [0,8,16])out.push({margin,persistence,cooldown,backoff});
 return out;
}

function id(c){return [c.margin,c.persistence,c.cooldown,c.backoff].join("-")}

function seeded(seed){
 let state=seed>>>0;
 return n=>{state=(Math.imul(state,1664525)+1013904223)>>>0;return (state>>>16)%n};
}

function freshScenarios(){
 const families=["jitter","transient","persistent","sparse","refusal_recovery","external_context","asymmetric"];
 const out=[];
 for(const family of families)for(const seed of [1729,7919]){
  const rand=seeded(seed),initialBand=seed===1729?2:5,alt=initialBand===2?5:2;
  const steps=[];
  for(let t=0;t<48;t++){
   let a=-62,b=-76,u=85,v=35,accept=true,extra={};
   const noise=()=>rand(7)-3;
   if(family==="jitter"){const flip=Math.floor(t/(seed===1729?2:4))%2;a=flip?-73:-63;b=flip?-63:-73;u=v=75;}
   if(family==="transient"){const width=1+Math.floor(t/12)%4,exc=t%12>=4&&t%12<4+width;if(exc){a=-80;b=-56;u=20;v=90}}
   if(family==="persistent"){if(seed===1729){a=-58-Math.min(25,Math.max(0,t-8));b=-70+Math.min(14,Math.max(0,t-8));u=90-Math.min(70,Math.max(0,t-8)*3);v=35+Math.min(55,Math.max(0,t-8)*3)}else if(t>=12){a=-82;b=-56;u=15;v=90}}
   if(family==="sparse"){a=-78;b=-58;u=20;v=85;if(t%7===2)extra.observation={complete:false};if(t%7===3)extra.observation={sampleTick:t-1};if(t%7===5)extra.observation={sampleTick:t-2};if(t%7===6)b=null;}
   if(family==="refusal_recovery"){a=-80;b=-56;u=20;v=90;accept=t>=12&&t<20||t>=33;}
   if(family==="external_context"){a=-79;b=-57;u=20;v=85;if(t===7||t===29)extra.externalBand=initialBand;if(t===15)extra.contextChange=true;if(t===23)extra.restart=true;}
   if(family==="asymmetric"){a=-80;b=-55;u=90;v=20;if(t>=32){u=30;v=80}}
   steps.push({proxy:{[initialBand]:a+noise(),[alt]:b===null?null:b+noise()},utility:{[initialBand]:u,[alt]:v},accept,...extra});
  }
  out.push({name:family+"_"+seed,family,seed,initialBand,steps});
 }
 return out;
}

function dominates(a,b){
 const keys=["regretUtilitySeconds","accepted","refused"];
 return keys.every(k=>a[k]<=b[k])&&keys.some(k=>a[k]<b[k]);
}

function pareto(rows){return rows.filter(a=>!rows.some(b=>dominates(b,a)))}

function summarize(rows){
 const keys=["regretUtilitySeconds","accepted","refused","roundtrips10s","abstain","falsePositiveRecommendations","badIntervals","eligibleOpportunities","eligibleMissedOpportunities"];
 const ids=[...new Set(rows.map(r=>r.id))];
 return ids.map(id=>{
  const a=rows.filter(r=>r.id===id),m={id,runs:a.length};
  for(const k of keys)m[k]=a.reduce((n,r)=>n+r.metrics[k],0);
  m.worstRegret=Math.max(...a.map(r=>r.metrics.regretUtilitySeconds));
  return m;
 });
}

function costMin(rows,c,d){
 const cost=x=>x.regretUtilitySeconds+c*x.accepted+d*x.refused;
 const min=Math.min(...rows.map(cost));
 return {c,d,min,ids:rows.filter(x=>cost(x)===min).map(x=>x.id)};
}

function runGrid(){
 const cases=freshScenarios(),configs=grid(),rows=[];
 for(const s of cases){
  for(const policy of ["hold","threshold"]){const x=simulate(s,policy);rows.push({id:policy,family:s.family,scenario:s.name,metrics:x.metrics});}
  for(const c of configs){const x=simulate(s,"smart",c);rows.push({id:id(c),family:s.family,scenario:s.name,metrics:x.metrics});}
 }
 const aggregate=summarize(rows),front=pareto(aggregate),families=[...new Set(cases.map(x=>x.family))].map(f=>{const a=summarize(rows.filter(x=>x.family===f));return {family:f,front:pareto(a).map(x=>x.id),reference:a.filter(x=>["hold","threshold","8-3-5-8"].includes(x.id))}});
 const costs=[0,20,80].flatMap(c=>[0,5,20].map(d=>costMin(aggregate,c,d)));
 return {rows,aggregate,front,families,costs};
}
export {grid,id,freshScenarios,dominates,pareto,summarize,costMin,runGrid};
