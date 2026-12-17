// SPDX-License-Identifier: GPL-2.0-only
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {report} from './report.mjs';
import {reportPrimaryFreq,roster} from './adapter.mjs';
import {describeHistorical} from '../pragmatic-p2/observer-output.mjs';
const load=n=>JSON.parse(readFileSync(new URL(n,import.meta.url),'utf8'));
const p=load('./r24-serializer-fixtures.json').pages[0],native=load('./r24-native-report-fixtures.json');
const id='02:ca:fe:aa:bb:cc',ap='02:ac:ca:01:01:01',alt='02:ac:ca:01:01:02';
const pg=(n,offset=0)=>({offset,returned:n,has_more:false});
const frame=(client=id,bssid=ap)=>({segment:'audit',query:{scope:'unfiltered'},page:{...p,monotonic_ms:10000,uplink:[{...p.uplink[2],mac:client,bssid,freq_mhz:2462,ap_context:2,association_epoch:1,collected_ms:9999,collection_age_ms:1}],downlink:[],request_history:{...p.request_history,requests:[]},pagination:{...p.pagination,uplink:pg(1),downlink:pg(0),requests:pg(0)}}});
const beacon=()=>({...p.downlink[0],mac:id,receiver_bssid:ap,target_bssid:alt,target_context_at_receive:5,target_context_current:5,association_epoch_at_receive:1,association_epoch_current:1,compatible_request_sent_ms:9998,received_ms:9999,last_received_ms:9999,receive_age_ms:1,last_receive_age_ms:1,fresh:true,rsni_raw:36,rsni_status:'in_range',standard_rsni_db_x2:16,possible_repeat:false,possible_repeat_count:0,report_late:false,report_incapable:false,report_refused:false,report_metadata:{...p.downlink[0].report_metadata,'rep-mode':0},quality:structuredClone(p.downlink[1].quality)});
const target2={...beacon(),target_bssid:'02:ac:ca:01:01:03',target_context_at_receive:6,target_context_current:6,rcpi_raw:100,standard_rcpi_dbm_x2:-120};
function withReports(rows,offset=0,more=false,limit=16){
 const f=frame();f.page.downlink=rows;Object.assign(f.page.pagination,{limit_per_array:limit,requested_limit_per_array:limit,downlink:{...pg(rows.length,offset),has_more:more,...(more?{next_offset:offset+rows.length}:{})}});return f;
}
const show=(f,clientId=id,metadata=null)=>describeHistorical({kind:'historical_p1',frames:[f],clientId,metadata});
let n=0;function check(name,fn){fn();console.log('Z PASS '+name);n++}
check('P25 complete singleton is positive but unverified',()=>{const x=show(withReports([beacon()]));assert.equal(x.observation.alternative.rcpiDbm,-41);assert.equal(x.observation.alternative.reason,'not_current_target_signal');assert.equal(x.observation.signal.value,-53);assert.equal(x.prediction.status,'abstain');assert.equal(x.action,false);assert.equal(x.authority,false)});
check('P25 downlink completeness independent of uplink',()=>{for(const f of [withReports([beacon()],0,true,1),withReports([target2],1,false,1)]){const x=show(f).observation;assert.equal(x.signal.value,-53);assert.equal(x.bandGHz,2);assert.equal(x.alternative.rcpiDbm,null);assert.equal(x.alternative.reason,'downlink_coverage_incomplete');assert.equal(x.alternative.coverage.uplink,'complete_visible_page');assert.equal(x.alternative.coverage.downlink,'partial_or_filtered')}});
check('P25 complete multiple reports ambiguous in either order',()=>{for(const rows of [[beacon(),target2],[target2,beacon()]]){const x=show(withReports(rows)).observation.alternative;assert.equal(x.rcpiDbm,null);assert.equal(x.reason,'multiple_usable_reports');assert.equal(x.coverage.downlink,'complete_visible_page')}});
check('P25 empty complete differs from empty tail',()=>{assert.equal(show(withReports([])).observation.alternative.reason,'no_usable_report');assert.equal(show(withReports([],1)).observation.alternative.reason,'downlink_coverage_incomplete')});
check('P25 invalid STA never receives signal or alternative',()=>{for(const mac of ['00:00:00:00:00:00','01:ca:fe:aa:bb:cc','ff:ff:ff:ff:ff:ff']){const x=show(frame(mac),mac).observation;assert.equal(x.signal.value,null);assert.equal(x.bandGHz,null);assert.equal(x.alternative.rcpiDbm,null)}});
check('P25 placeholder AP keeps band only',()=>{for(const bssid of ['00:00:00:00:00:00','01:ca:fe:aa:bb:cc','ff:ff:ff:ff:ff:ff']){const x=show(frame(id,bssid)).observation;assert.equal(x.bandGHz,2);assert.equal(x.signal.value,null);assert.equal(x.alternative.rcpiDbm,null)}});
check('P25 historical placeholder AP transitions retained',()=>{const x=report(native.frames.filter(f=>f.epoch<=2),'02:00:00:00:00:01');assert.equal(x.current.stability.observedChanges,2);assert.equal(x.current.signal.value,null)});
const cap=v=>({'bss-transition-management':v});
check('P25 metadata case normalized with letter-bearing identity',()=>{for(const key of [id,id.toUpperCase()]){const m={clients:{a:{[key]:cap(true)}}};assert.equal(report([frame()],id.toUpperCase(),m).metadata.capabilities?.btm,true,'P25 metadata case normalized with letter-bearing identity');assert.deepEqual(show(frame(),id,m),show(frame(),id.toUpperCase(),m))}});
check('P25 metadata collisions across and within maps withheld',()=>{for(const clients of [{a:{[id]:cap(true)},b:{[id.toUpperCase()]:cap(false)}},{a:{[id.toUpperCase()]:cap(false)},b:{[id]:cap(true)}},{a:{[id]:cap(true),[id.toUpperCase()]:cap(false)}}])assert.equal(report([frame()],id,{clients}).metadata.capabilities,null)});
check('P25 duplicate roster identities invalidated in either order',()=>{const expected=[{name:'a',bssid:ap,freq:2462},{name:'b',bssid:alt,freq:5745}],nodes={a:expected[0],b:{...expected[1],bssid:ap.toUpperCase()}};for(const ns of [nodes,{b:nodes.b,a:nodes.a}]){const x=roster(expected,ns);assert.equal(x.status,'unknown');assert.equal(x.channels.length,2);assert(x.channels.every(c=>c.validIdentity===false))}});
check('P25 producer primary frequency mapping bounded',()=>{for(const [op,ch,f] of [[81,11,2462],[82,14,2484],[115,36,5180],[118,64,5320],[121,140,5700],[124,149,5745],[125,165,5825],[124,165,0],[115,37,0],[81,14,0],['124',149,0],[124,'149',0]])assert.equal(reportPrimaryFreq({'op-class':op,channel:ch}),f)});
check('P25 independent contradictory frequency fields withdraw alternative',()=>{for(const patch of [{target_freq_mhz:2462},{target_freq_at_receive_mhz:2462},{target_freq_current_mhz:2462},{report_primary_freq_mhz:2462},{report_metadata:{...beacon().report_metadata,channel:153}},{report_metadata:{...beacon().report_metadata,'op-class':81}},{report_metadata:{'rep-mode':0}},{target_context_current:6}]){const x=show(withReports([{...beacon(),...patch}])).observation;assert.equal(x.signal.value,-53);assert.equal(x.alternative.rcpiDbm,null)}});
check('P258 reference quality requires coherent beacon metadata and correlation',()=>{
 const positive=beacon();assert.equal(positive.correlation_status,'compatible');assert.equal(show(withReports([positive])).observation.alternative.rcpiDbm,-41);
 const cases=[d=>delete d.report_metadata['start-time'],d=>d.report_metadata['start-time']=0,d=>d.report_metadata['start-time']=Number.MAX_SAFE_INTEGER+1,d=>d.report_metadata['start-time']='123',d=>delete d.report_metadata.duration,d=>d.report_metadata.duration=-1,d=>d.report_metadata.duration='50',...['no_local_request','ambiguous','outside_window','scope_mismatch','insufficient_metadata','rpc_unconfirmed','association_invalidated','history_incomplete','ap_context_invalidated',null].map(s=>d=>d.correlation_status=s)];
 for(const edit of cases){const d=beacon();edit(d);const x=show(withReports([d])).observation;assert.equal(x.alternative.rcpiDbm,null);assert.equal(x.signal.value,-53);assert.equal(x.alternative.reason,'no_usable_report')}
 const z=beacon();z.report_metadata.duration=0;assert.equal(show(withReports([z])).observation.alternative.rcpiDbm,-41);
});
assert.equal(n,13);
