// SPDX-License-Identifier: GPL-2.0-only
import {forecastFactory,positive} from './trend.mjs';
import {simulate} from './simulator.mjs';
function random(seed){let x=seed>>>0;return n=>{x=(Math.imul(x,1664525)+1013904223)>>>0;return (x>>>16)%n}}

function cases(){
 const out=[];
 for(const family of ["linear","stationary","curved","abrupt","sparse","provenance","asymmetric"])for(const seed of [2311,9283]){
  const rnd=random(seed),initialBand=seed===2311?2:5,alt=initialBand===2?5:2,steps=[];
  for(let t=0;t<48;t++){
   let a=-58,b=-76,u=85,v=30,extra={},accept=true;
   if(family==="linear"||family==="sparse"||family==="provenance"){a=-58-Math.min(30,Math.max(0,t-5));b=-76+Math.min(20,Math.max(0,t-5));u=Math.max(20,85-Math.max(0,t-5)*3);v=Math.min(90,30+Math.max(0,t-5)*3)}
   if(family==="stationary"){a=-70;b=-63;u=v=65}
   if(family==="curved"){a=-69+Math.round(10*Math.cos(t*Math.PI/9));b=-69-Math.round(10*Math.cos(t*Math.PI/9));u=a>b?80:35;v=a>b?35:80}
   if(family==="abrupt"){const flip=Math.floor(t/8)%2;a=flip?-82:-57;b=flip?-56:-81;u=flip?20:90;v=flip?90:20}
   if(family==="asymmetric"){a=-80;b=-55;u=90;v=20}
   if(family==="sparse"){if(t%9===4)extra.observation={complete:false};if(t%9===5)extra.observation={sampleTick:t-1};if(t%9===7)extra.observation={sampleTick:t-2}}
   if(family==="provenance"){if(t===13||t===34)extra.restart=true;if(t===25)extra.contextChange=true;if(t===18||t===39)extra.externalBand=initialBand;accept=t%11!==0}
   const noise=family==="stationary"?4:family==="curved"?2:1;
   const truth={[initialBand]:a,[alt]:b};
   const proxy={[initialBand]:a+rnd(2*noise+1)-noise,[alt]:b+rnd(2*noise+1)-noise};
   if(family==="sparse"&&t%9===8)proxy[alt]=null;
   steps.push({proxy,truth,utility:{[initialBand]:u,[alt]:v},accept,...extra});
  }
  out.push({name:family+"_"+seed,family,initialBand,steps});
 }
 return out;
}

function counters(){return {issued:0,abstained:0,censored:0,scored:0,currentAE:0,targetAE:0,gapAE:0,tp:0,fp:0,tn:0,fn:0}}

function score(m,p,truth){
 m.scored++;m.currentAE+=Math.abs(p.current-truth.current);m.targetAE+=Math.abs(p.target-truth.target);m.gapAE+=Math.abs((p.target-p.current)-(truth.target-truth.current));
 m[positive(p)?positive(truth)?"tp":"fp":positive(truth)?"fn":"tn"]++;
}

function forecastStudy(s){
 const f=forecastFactory(),lastValue=counters(),trend=counters(),pairedBaseline=counters(),pending=[],records=[];
 let session=1,context=1,epoch=1,band=s.initialBand;const alt=band===2?5:2,samples=[];
 for(let tick=0;tick<s.steps.length;tick++){
  const x=s.steps[tick];if(x.restart){session++;context=1;epoch=1}if(x.contextChange){context++;epoch++}if(x.externalBand!==undefined&&x.externalBand!==band)throw Error("fixed association study");
  const key=[session,context,epoch,band].join("/");
  // A horizon outcome is scored at the realized tick, never supplied to f.
  for(const q of pending.filter(q=>q.due===tick)){
   if(q.key!==key){if(q.baseline)lastValue.censored++;if(q.trend){trend.censored++;pairedBaseline.censored++}}
   else{const truth={current:x.truth[band],target:x.truth[alt]};if(q.baseline)score(lastValue,q.baseline,truth);if(q.trend){score(trend,q.trend,truth);score(pairedBaseline,q.baseline,truth)}}
  }
  const fresh={current:x.proxy[band],target:x.proxy[alt],pairSession:session,pairContext:context,pairEpoch:epoch};samples.push(fresh);
  const sampleTick=x.observation?.sampleTick??tick,sample=samples[sampleTick];
  const o={kind:"synthetic_comparable_pair",client:"fixed",tick,band,session,context,epoch,complete:true,ambiguous:false,...sample,sampleTick,...x.observation};
  const p=f(o);records.push({tick,...p});
  if(p.baseline)lastValue.issued++;else lastValue.abstained++;
  if(p.trend){trend.issued++;pairedBaseline.issued++}else{trend.abstained++;pairedBaseline.abstained++}
  const due=tick+3;if(due>=s.steps.length){if(p.baseline)lastValue.censored++;if(p.trend){trend.censored++;pairedBaseline.censored++}}
  else pending.push({due,key,baseline:p.baseline,trend:p.trend});
 }
 return {scenario:s.name,family:s.family,opportunities:s.steps.length,lastValue,trend,pairedBaseline,records,action:false,authority:false};
}

function run(){
 const ss=cases(),forecasts=ss.map(forecastStudy),policies=ss.flatMap(s=>[simulate(s,"smart"),simulate(s,"smart",undefined,"trend_veto")]);
 return {forecasts,policies};
}
export {cases,forecastStudy,run};
