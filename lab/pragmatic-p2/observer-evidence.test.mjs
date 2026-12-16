// SPDX-License-Identifier: GPL-2.0-only
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const manifestBytes=readFileSync(new URL('./observer-evidence.json',import.meta.url));
const manifest=JSON.parse(manifestBytes);
const sha256=x=>createHash('sha256').update(x).digest('hex');
const lines=readFileSync(process.argv[2],'utf8').split('\n');
const parse=p=>lines.filter(x=>x.startsWith(p+' {')).map(x=>JSON.parse(x.slice(x.indexOf('{'))));
const p21=parse('P2 RESULT'),p22=parse('P22 ROW'),[s22]=parse('P22 SUMMARY'),f23=parse('P23 FORECAST'),p23=parse('P23 POLICY'),[control]=parse('P23 VETO CONTROL');
const unique=(a,k)=>new Set(a.map(k)).size===a.length;
let n=0;function check(name,ok){assert.ok(ok,name);n++;console.log('Z PASS '+name)}
check('P2.1 evidence record count and identity',p21.length===manifest.p21.runs&&unique(p21,x=>x.scenario+'/'+x.policy)&&new Set(p21.map(x=>x.scenario)).size===manifest.p21.scenarios&&new Set(p21.map(x=>x.policy)).size===manifest.p21.policies);
check('P2.2 evidence record count and identity',p22.length===manifest.p22.runs&&unique(p22,x=>x.scenario+'/'+x.id)&&new Set(p22.map(x=>x.scenario)).size===manifest.p22.scenarios&&new Set(p22.map(x=>x.id)).size===manifest.p22.configsIncludingBaselines&&p22.reduce((n,x)=>n+x.metrics.steps,0)===manifest.p22.ticks);
check('P2.2 reference and frontier exact',s22.front.length===manifest.p22.paretoCount&&JSON.stringify(s22.aggregate.filter(x=>['hold','threshold','8-3-5-8'].includes(x.id)))===JSON.stringify(manifest.p22.reference));
check('P2.3 evidence record count and identity',f23.length===manifest.p23.scenarios&&p23.length===manifest.p23.policyRuns&&unique(f23,x=>x.scenario)&&unique(p23,x=>x.scenario+'/'+x.policy)&&f23.reduce((n,x)=>n+x.opportunities,0)===manifest.p23.opportunities);
const sum=(a,k)=>Object.fromEntries(Object.keys(a[0][k]).map(x=>[x,a.reduce((n,z)=>n+z[k][x],0)]));
check('P2.3 exact forecast totals', ['lastValue','trend','pairedBaseline'].every(k=>JSON.stringify(sum(f23,k))===JSON.stringify(manifest.p23[k])));
const keys=['regretUtilitySeconds','accepted','refused','roundtrips10s','falsePositiveRecommendations','eligibleMissedOpportunities','vetoes'];
const total=k=>Object.fromEntries(keys.map(x=>[x,p23.filter(z=>z.policy===k).reduce((n,z)=>n+(z.metrics[x]??0),0)]));
check('P2.3 exact policy totals and supplemental control',JSON.stringify(total('smart'))===JSON.stringify(manifest.p23.policy.smart)&&JSON.stringify(total('trend_veto'))===JSON.stringify(manifest.p23.policy.trendVeto)&&JSON.stringify(control)===JSON.stringify(manifest.p23.supplementalControl));
check('negative results not hidden',manifest.p23.trend.currentAE+manifest.p23.trend.targetAE>manifest.p23.pairedBaseline.currentAE+manifest.p23.pairedBaseline.targetAE&&manifest.p23.trend.scored===manifest.p23.pairedBaseline.scored&&manifest.p23.policy.trendVeto.vetoes===0&&manifest.p23.disposition==='experimental_not_promoted');
check('evidence explicitly synthetic no action',manifest.scope==='synthetic_experiments_not_client_data'&&!manifest.action&&!manifest.authority);
// Freeze the exact experimental records, not just aggregates or cardinalities.
// Digest independently derived from the audited CI/job and reproduced local records;
// excludes P2 HISTORICAL NEGATIVE, which the original workflow does not tee here.
const records=lines.filter(x=>/^(P2 RESULT|P22 ROW|P22 SUMMARY|P23 FORECAST|P23 POLICY|P23 VETO CONTROL) \{/.test(x));
check('P25 exact historical experiment record stream',records.length===1266&&sha256(records.join('\n')+'\n')==='228ce3dd39ca4be6f233c2d945cad8479ab36efbe3e1eb0fc05b4ab5a1c2e3fe');
check('P25 immutable original evidence manifest',sha256(manifestBytes)==='997bcc6d2e2073b55f0ecb6a45e67ea2a5dadba7039e216a737a2b72538b6761'&&manifest.contract==='pragmatic_observer_experiment_evidence_v1'&&manifest.action===false&&manifest.authority===false&&manifest.source.commit==='e5d00af7e46949d4ddae21d809601cfb641e6279'&&manifest.source.run===49601707350&&manifest.source.job===152746513617);
if(n!==10)throw Error('count');
console.log('P24 EVIDENCE VERIFIED '+JSON.stringify({source:manifest.source,p21:p21.length,p22:p22.length,forecasts:f23.length,policies:p23.length}));
