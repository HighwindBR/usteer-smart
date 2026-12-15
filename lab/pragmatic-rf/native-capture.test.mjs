// SPDX-License-Identifier: GPL-2.0-only
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {adaptPage,track,roster,capabilities} from './adapter.mjs';
const e=JSON.parse(readFileSync(process.argv[2],'utf8'));
const id='02:00:00:00:00:01';
const f=e.frames;
function check(name,v){assert.ok(v,name);console.log('Z PASS '+name)}
check('12 actual daemon telemetry captures',f.length===12&&f.every(x=>adaptPage(x.page,x.query).valid));
const first=f.filter(x=>x.epoch<=2);
const obs=track(first,id);
check('actual daemon observed roundtrip with rereads',obs.pattern==='band_roundtrip_observed'&&obs.changes===2&&obs.history.map(x=>x.band).join(',')==='2,5,2');
check('actual empty association breaks continuity',track(f.filter(x=>x.epoch<=3),id).pattern==='unknown');
const partial=f.filter(x=>x.label.startsWith('partial')||x.label==='empty-tail');
check('actual partial and tail not merged',partial.length===3&&partial.every(x=>adaptPage(x.page,x.query).view==='partial_or_filtered'));
check('actual recovery no inherited changes',track(f,id).changes===0&&track(f,id).pattern==='no_roundtrip_observed');
check('actual no fabricated RF target',f.every(x=>{const a=adaptPage(x.page,x.query);return a.authority===false&&a.action===false&&a.reports.length===0}));
const expected=[{name:'hostapd.synthetic-a',bssid:'02:00:00:00:01:01',freq:2462},{name:'hostapd.synthetic-b',bssid:'02:00:00:00:01:02',freq:5180}];
check('actual placeholder BSSID not authoritative',e.metadata.every(m=>roster(expected,m.nodes).authority===false));
check('actual connected_clients capability projection separate',e.metadata.filter(m=>m.epoch===0||m.epoch===1||m.epoch===2).every(m=>Object.values(m.clients).every(n=>Object.values(n).every(c=>capabilities(c).btmResponse===null))));
check('actual legacy action counters zero',Object.values(e.diagnostics).every(x=>x===0));
console.log('P1 EVIDENCE '+JSON.stringify({observed:obs,queries:e.counts,ap_calls:e.ap_calls,scope:e.scope}));
