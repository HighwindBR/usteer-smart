// SPDX-License-Identifier: GPL-2.0-only
import {individualAddress,adaptPage,track,roster,capabilities} from './adapter.mjs';
import {boundedFrames,describe} from './diagnostics.mjs';
function report(frames,id,metadata=null){
 const validId=individualAddress(id);
 id=validId?id.toLowerCase():null;
 const window=boundedFrames(frames);
 const last=window[window.length-1];
 const empty={status:"unknown",value:null,reason:"not_exposed_by_r24",rfAge:"unknown"};
 const a=last?adaptPage(last.page,last.query):null;
 const history=validId&&last&&a?.valid?track(window,id):null;
 const current=describe(a,id,history);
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
  if(candidates.length===1)cap=capabilities(candidates[0]);
 }
 const rf=current.signal.value;
 const level=rf===null?"unknown":rf<=-75?"low_observed_rssi":rf>=-60?"higher_observed_rssi":"intermediate_observed_rssi";
 // Descriptive cutoffs, not calibrated performance or steering policy.
 return {contract:"pragmatic_p1_report_v1",scope:"offline_lab",pageView:a?.valid?a.view:"unknown",current:{...current,signalLevel:level,signalLevelMeaning:"illustrative_rssi_only_not_link_health"},link:{txPhy:{...empty,unit:"Mbit/s",direction:"ap_to_client"},rxPhy:{...empty,unit:"Mbit/s",direction:"client_to_ap"},retries:{...empty,unit:"driver_counter_delta",direction:"ap_to_client"}},metadata:{relation:"separate_non_atomic_observation",collectionAge:"unknown",roster:rs?.status??"unknown",channels,capabilities:cap},retention:{inputFramesMax:256,windowMs:60000,storage:"none",identity:"caller_local_only",continuity:"not_proven"},action:false,authority:false};
}
export {report};
