// SPDX-License-Identifier: GPL-2.0-only
import {simulate,scenarios,reference,decideFactory} from './simulator.mjs';
import {grid,id,freshScenarios,dominates,pareto,costMin,runGrid} from './sensitivity.mjs';
function checks(emit){
 let count=0;const check=(name,ok)=>{if(!ok)throw Error(name);emit("Z PASS "+name);count++};
 const configs=grid(),cases=freshScenarios(),g=runGrid();
 check("fixed grid 81 unique configurations",configs.length===81&&new Set(configs.map(id)).size===81);
 check("14 fresh equal-length scenarios both initial bands",cases.length===14&&cases.every(x=>x.steps.length===48)&&new Set(cases.map(x=>x.initialBand)).size===2);
 check("1162 unique scenario-policy rows",g.rows.length===1162&&new Set(g.rows.map(x=>x.scenario+"/"+x.id)).size===1162);
 check("deterministic grid and results",JSON.stringify(g)===JSON.stringify(runGrid()));
 check("original 12 default reference paths identical",scenarios().every(s=>JSON.stringify(simulate(s,"smart"))===JSON.stringify(simulate(s,"smart",reference))));
 check("all run counts conserved",g.rows.every(({metrics:m})=>m.steps===48&&m.steps===m.abstain+m.hold+m.recommend&&m.recommend===m.accepted+m.refused&&m.eligible===m.hold+m.recommend));
 check("all grid runs have no authority/action",cases.every(s=>configs.every(c=>{const x=simulate(s,"smart",c);return !x.action&&!x.authority&&x.rows.every(y=>!y.decision.action&&!y.decision.authority)})));
 check("oracle mutation never changes grid path",cases.every(s=>configs.every(c=>JSON.stringify(simulate(s,"smart",c).rows)===JSON.stringify(simulate({...s,steps:s.steps.map(x=>({...x,utility:{2:x.utility[5],5:x.utility[2]}}))},"smart",c).rows))));
 check("future mutation never changes grid prefix",cases.every(s=>configs.every(c=>JSON.stringify(simulate({...s,steps:s.steps.slice(0,24)},"smart",c).rows)===JSON.stringify(simulate({...s,steps:s.steps.map((x,i)=>i<24?x:{...x,proxy:{2:-52,5:-90},utility:{2:100,5:0},accept:false})},"smart",c).rows.slice(0,24)))));
 const bad=[null,{}, {...reference,margin:0},{...reference,persistence:6},{...reference,cooldown:-1},{...reference,backoff:17},{...reference,unexpected:1}];
 check("invalid config and non-smart override rejected",bad.every(c=>{try{decideFactory("smart",c);return false}catch{return true}})&&(()=>{try{decideFactory("threshold",reference);return false}catch{return true}})());
 const mutable={...reference};const p=decideFactory("smart",mutable);mutable.persistence=1;
 const o=t=>({kind:"synthetic_comparable_pair",client:"a",tick:t,session:1,context:1,epoch:1,band:2,complete:true,ambiguous:false,pairSession:1,pairContext:1,pairEpoch:1,pairBand:2,sampleTick:t,current:-80,target:-55});
 check("caller mutation does not alter policy",p.decide(o(0)).kind==="hold");
 check("pareto excludes all dominated and retains all nondominated",g.aggregate.every(a=>g.front.includes(a)===!g.aggregate.some(b=>dominates(b,a))));
 const a={id:"a",regretUtilitySeconds:4,accepted:2,refused:1},b={...a,id:"b"},c={id:"c",regretUtilitySeconds:5,accepted:2,refused:1},d={id:"d",regretUtilitySeconds:3,accepted:3,refused:1};
 check("pareto equal tuples keep both ties",pareto([a,b,c,d]).map(x=>x.id).join()==="a,b,d");
 check("cost arithmetic and ties",costMin([a,b,c,d],20,5).min===49&&costMin([a,b,c,d],20,5).ids.join()==="a,b");
 check("all nine cost surfaces report exact minima",g.costs.length===9&&g.costs.every(x=>g.aggregate.every(y=>y.regretUtilitySeconds+x.c*y.accepted+x.d*y.refused>=x.min)&&x.ids.length>0));
 check("families and aggregate all configs included",g.aggregate.length===83&&g.aggregate.every(x=>x.runs===14)&&g.families.length===7&&g.families.every(f=>f.front.length>0));
 check("asymmetric utility adverse control remains",g.families.find(x=>x.family==="asymmetric").reference.find(x=>x.id==="8-3-5-8").regretUtilitySeconds>g.families.find(x=>x.family==="asymmetric").reference.find(x=>x.id==="hold").regretUtilitySeconds);
 check("sparse evidence abstains",g.rows.filter(x=>x.family==="sparse").every(x=>x.metrics.abstain>0));
 check("zero cooldown/backoff truly distinct from reference",g.rows.some(x=>x.id==="8-3-0-0"&&x.metrics.refused!==g.rows.find(y=>y.id==="8-3-5-8"&&y.scenario===x.scenario).metrics.refused));
 return {count,g};
}
const {count,g}=checks(console.log);
if(count!==19)throw Error('test count '+count);
for(const x of g.rows)console.log('P22 ROW '+JSON.stringify(x));
console.log('P22 SUMMARY '+JSON.stringify({aggregate:g.aggregate,front:g.front,families:g.families,costs:g.costs}));
