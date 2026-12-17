// SPDX-License-Identifier: GPL-2.0-only
import {individualAddress,adaptPage,track,roster,capabilities} from './adapter.mjs';
import {boundedFrames,describe} from './diagnostics.mjs';
// Compare final equal-clock readings without assigning order from array position.
function resolveTies(window,id,a,current){
 const temporal={status:a?.valid?"no_equal_clock_conflict_observed":"unavailable",associationConflict:false,signalConflict:false,alternativeConflict:false};
 if(!a||!window.length)return temporal;
 // The last invalid page has no atMs in the adapter result; use the frame timestamp.
 const tick=window.at(-1).page.monotonic_ms;
 const tied=window.filter(f=>f.page.monotonic_ms===tick);
 if(tied.length<2)return temporal;
 const views=tied.map(f=>adaptPage(f.page,f.query));
 const signature=x=>{
  const c=x.valid?x.clients.find(y=>y.id===id):null;
  const links=(c?.links??[]).map(u=>JSON.stringify([u.bssid,u.freq,u.context,u.epoch])).sort();
  const u=c?.association==="unique_in_visible_page"&&c.links.length===1?c.links[0]:null;
  const sig=u&&individualAddress(u.bssid)?u.signal:null;
  const reports=x.valid?x.reports.filter(y=>y.id===id).map(y=>JSON.stringify([y.receiver,y.target,y.source,y.receivedMs,y.receiverContext,y.receiverEpoch,y.receiverFreq,y.targetContext,y.targetFreq,y.rcpiRaw,y.rsniRaw,y.targetEvidence,y.targetDbm])).sort():[];
  return {association:JSON.stringify([x.valid,x.view,c?.association??null,links]),signal:JSON.stringify(sig),alternative:JSON.stringify([x.coverage?.downlink??"unknown",reports])};
 };
 const keys=views.map(signature),diff=k=>new Set(keys.map(x=>x[k])).size>1;
 temporal.associationConflict=diff("association");temporal.signalConflict=diff("signal");temporal.alternativeConflict=diff("alternative");
 const coverage=current.alternative.coverage;
 for(const k of ["uplink","downlink","requests"])if(new Set(views.map(v=>v.coverage?.[k]??"unknown")).size>1)coverage[k]="unknown";
 const coverageConflict=["uplink","downlink","requests"].some(k=>new Set(views.map(v=>v.coverage?.[k]??"unknown")).size>1);
 if(temporal.associationConflict||temporal.signalConflict||temporal.alternativeConflict||coverageConflict)temporal.status="equal_clock_conflict";
 if(temporal.associationConflict){
  current.bandGHz=null;
  current.stability={...current.stability,pattern:"unknown",observedChanges:null,coverage:{usableReads:0,spanMs:null,capacityLimited:false,breakReason:"equal_clock_association_conflict"}};
 }
 if(temporal.associationConflict||temporal.signalConflict)current.signal={status:"unknown",value:null,reason:temporal.associationConflict?"equal_clock_association_conflict":"equal_clock_signal_conflict",unit:"dBm",direction:"client_to_ap"};
 if(temporal.associationConflict||temporal.alternativeConflict)current.alternative={...current.alternative,status:"unknown",rcpiDbm:null,reason:temporal.associationConflict?"equal_clock_association_conflict":"equal_clock_alternative_conflict"};
 return temporal;
}

// Only comparable, individually bound, usable measurements can supply a value.
// Read age is deliberately excluded from identity. Conflicts are retained only
// in the caller's bounded suffix, never persisted or carried across segments.
function measurementConflicts(window,id,a,current){
 const signals=new Map(),beacons=new Map();
 const add=(map,key,value)=>{if(!map.has(key))map.set(key,new Set());map.get(key).add(value)};
 const ukey=u=>JSON.stringify([u.id,u.bssid,u.freq,u.context,u.epoch,u.signal.source,u.signal.collectedMs]);
 const bkey=b=>JSON.stringify([b.id,b.receiver,b.target,b.source,b.receiverContext,b.receiverEpoch,b.receiverFreq,b.receivedMs]);
 const bvalue=b=>JSON.stringify([b.targetContext,b.targetFreq,b.rcpiRaw,b.rsniRaw]);
 const unique=x=>{const c=x?.valid?x.clients.find(y=>y.id===id):null;return c?.association==="unique_in_visible_page"&&c.links[0].identityValid?c.links[0]:null};
 for(const f of window){
  if(!f.query)continue;
  const x=adaptPage(f.page,f.query),u=unique(x);
  if(u?.signal)add(signals,ukey(u),u.signal.dbm);
  for(const b of x.reports)if(b.id===id&&b.targetEvidence==="recent_report_unverified")add(beacons,bkey(b),bvalue(b));
 }
 const u=unique(a);
 const signal=current.signal.status==="observed"&&!!u?.signal&&(signals.get(ukey(u))?.size??0)>1;
 const alternative=current.alternative.status==="recent_unverified_report"&&a.reports.some(b=>b.id===id&&b.targetEvidence==="recent_report_unverified"&&(beacons.get(bkey(b))?.size??0)>1);
 if(signal)current.signal={status:"unknown",value:null,reason:"conflicting_collection_in_window",unit:"dBm",direction:"client_to_ap"};
 if(alternative)current.alternative={...current.alternative,status:"unknown",rcpiDbm:null,reason:"conflicting_reception_in_window"};
 return {signal,alternative};
}

function report(frames,id,metadata=null){
 const validId=individualAddress(id);
 id=validId?id.toLowerCase():null;
 const window=boundedFrames(frames);
 const last=window[window.length-1];
 const empty={status:"unknown",value:null,reason:"not_exposed_by_r24",rfAge:"unknown"};
 const a=last?adaptPage(last.page,last.query):null;
 const history=validId&&last&&a?.valid?track(window,id):null;
 const current=describe(a,id,history);
 current.temporal=resolveTies(window,id,a,current);
 current.measurementConflicts=measurementConflicts(window,id,a,current);
 current.stability.coverage.windowDiscardedFrames=Array.isArray(frames)&&frames.length<=256?frames.length-window.length:null;
 // A discarded prefix can be a different clock/segment, not a continuous history.
 current.stability.coverage.windowBoundary=window.length===0?"unavailable":frames.length===window.length?"input_start":"bounded_suffix";
 // Separate, non-atomic metadata projection; never grant association authority.
 const rs=metadata?roster(metadata.expected,metadata.nodes):null;
 const channels=rs?rs.channels.map(c=>({frequencyMHz:c.freq,identityValid:c.validIdentity,legacyLoad:c.load,legacyNoiseDbm:c.noise,collectionAge:"unknown",validity:"legacy_unverified",validatedOccupationPercent:null})):[];
 const clients=metadata?.clients;
 let cap=null;
 if(validId&&clients&&typeof clients==="object"&&!Array.isArray(clients)&&Object.keys(clients).length<=16){
  const candidates=[];
  for(const node of Object.values(clients)){
   if(!node||typeof node!=="object"||Array.isArray(node)||Object.keys(node).length>32){candidates.length=0;break}
   for(const key of Object.keys(node))if(key.toLowerCase()===id)candidates.push(node[key]);
  }
  if(candidates.length===1&&candidates[0]!==null&&typeof candidates[0]==="object"&&!Array.isArray(candidates[0]))cap=capabilities(candidates[0]);
 }
 const rf=current.signal.value;
 const level=rf===null?"unknown":rf<=-75?"low_observed_rssi":rf>=-60?"higher_observed_rssi":"intermediate_observed_rssi";
 // Descriptive cutoffs, not calibrated performance or steering policy.
 return {contract:"pragmatic_p1_report_v1",scope:"offline_lab",pageView:current.temporal.associationConflict?"unknown":a?.valid?a.view:"unknown",current:{...current,signalLevel:level,signalLevelMeaning:"illustrative_rssi_only_not_link_health"},link:{txPhy:{...empty,unit:"Mbit/s",direction:"ap_to_client"},rxPhy:{...empty,unit:"Mbit/s",direction:"client_to_ap"},retries:{...empty,unit:"driver_counter_delta",direction:"ap_to_client"}},metadata:{relation:"separate_non_atomic_observation",collectionAge:"unknown",roster:rs?.status??"unknown",channels,capabilities:cap},retention:{inputFramesMax:256,windowMs:60000,storage:"none",identity:"caller_local_only",continuity:"not_proven"},action:false,authority:false};
}
export {report};
