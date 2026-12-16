// SPDX-License-Identifier: GPL-2.0-only
// Offline projection only. No external parser, transport, authentication or runtime action.
import {report} from '../pragmatic-rf/report.mjs';
import {adaptPage,individualAddress} from '../pragmatic-rf/adapter.mjs';
import {boundedFrames} from '../pragmatic-rf/diagnostics.mjs';
import {describeSynthetic} from './observer-output.mjs';
import {readOutputV2} from './observer-output-v2-schema.mjs';
const record=x=>x!==null&&typeof x==='object'&&!Array.isArray(x);
const historicalLimits=['no_current_rf_age','no_comparable_calibrated_pair','no_atomic_join','no_continuity_proof','no_operational_retention_qualification'];
const syntheticLimits=['synthetic_only','not_client_diagnostic','not_promoted','no_calibrated_probability','no_policy_benefit_demonstrated'];
const base=historical=>({contract:'pragmatic_observer_output_v2',version:2,scope:'offline_lab',action:false,authority:false,operationalStatus:'not_qualified',strictAuthority:'WAIT_AUTHORITY',kind:historical?'historical_description':'synthetic_forecast',origin:historical?'unattested_capture':'declared_synthetic_experiment',timeReference:historical?'capture_read_not_now':'synthetic_tick',sourceAssurance:'caller_declared_not_attested',binding:historical?'caller_local_request_only':'none',limitations:historical?[...historicalLimits]:[...syntheticLimits]});
const prediction=(status,reason,reference=null,trend=null)=>({status,reason,reference,trend,horizonTicks:reference?3:null,unit:reference?'synthetic_proxy_dB':null,rfAge:'unknown',confidenceProbability:null,policy:'not_evaluated',decisionTarget:null});
const unavailable=(historical,reason)=>readOutputV2({...base(historical),inputStatus:'unavailable_or_invalid',inputReason:reason,observation:null,prediction:prediction('abstain',historical?'historical_not_comparable':reason)});
function describeHistoricalV2(input){
 if(!record(input)||input.kind!=='historical_p1'||!Array.isArray(input.frames)||!input.frames.length||input.frames.length>256)return unavailable(true,'invalid_or_missing_input');
 if(!individualAddress(input.clientId))return unavailable(true,'invalid_station_identity');
 const id=input.clientId.toLowerCase(),window=boundedFrames(input.frames);
 if(!window.length)return unavailable(true,'invalid_or_missing_frame');
 const last=window.at(-1),a=adaptPage(last.page,last.query);
 const tied=window.filter(f=>f.page.monotonic_ms===last.page.monotonic_ms);
 if(!a.valid||tied.some(f=>!adaptPage(f.page,f.query).valid))return unavailable(true,'invalid_or_conflicting_page');
 const p=report(input.frames,id,input.metadata??null),c=p.current;
 // V2 cannot encode a conflict of measurement identity across distinct reads.
 // Fail closed until the explicitly versioned successor describes that state.
 if(c.measurementConflicts.signal||c.measurementConflicts.alternative)return unavailable(true,'invalid_or_conflicting_page');
 const scopes=new Set(tied.map(f=>f.query.scope));
 const queryScope=scopes.size===1?last.query.scope:'unknown';
 const coverage={...c.alternative.coverage};
 const match=a.clients.find(x=>x.id===id);
 const association=c.temporal.associationConflict?'equal_clock_conflict':coverage.uplink!=='complete_visible_page'?'partial_or_filtered':!match?'not_seen_visible_page':match.association==='unique_in_visible_page'?'unique_visible_page':'ambiguous_visible_page';
 const radioIdentity=association==='unique_visible_page'?(individualAddress(match.links[0].bssid)?'individual_address_format_only':'invalid_or_placeholder'):'unknown';
 const signalReason=c.signal.status==='observed'?c.signal.reason:c.temporal.associationConflict?'equal_clock_association_conflict':c.temporal.signalConflict?'equal_clock_signal_conflict':association!=='unique_visible_page'?association:radioIdentity!=='individual_address_format_only'?'radio_identity_unknown':c.signal.reason;
 const signal={status:c.signal.status,value:c.signal.value,unit:'dBm',direction:'client_to_ap',reason:signalReason,source:c.signal.source??null,collectionAgeMs:c.signal.collectionAgeMs??null,rfAge:'unknown'};
 const {coverage:_,...alternative}=c.alternative;
 const metadata={...p.metadata,capabilityStatus:p.metadata.capabilities?'single_declared_key':input.metadata==null?'not_provided':'absent_invalid_or_ambiguous',timeReference:'separate_read_not_joined'};
 return readOutputV2({...base(true),inputStatus:'parsed_projection',inputReason:'validated_visible_page_not_live',observation:{
   queryScope,coverage,pageView:p.pageView,association,radioIdentity,bandGHz:c.bandGHz===2?2.4:c.bandGHz,
   signal,signalLevel:c.signalLevel,signalLevelMeaning:c.signalLevelMeaning,stability:c.stability,alternative,temporal:c.temporal,link:p.link,metadata,retention:p.retention
 },prediction:prediction('abstain','historical_not_comparable')});
}
function describeSyntheticV2(input){
 const p=describeSynthetic(input),x=p.prediction;
 if(x.status==='abstain')return unavailable(false,x.reason);
 const pair=v=>v?{associatedProxyDb:v.current,alternativeProxyDb:v.target}:null;
 return readOutputV2({...base(false),inputStatus:'parsed_projection',inputReason:'synthetic_only',observation:null,prediction:prediction(x.status,x.reason,pair(x.reference),pair(x.trend))});
}
export {describeHistoricalV2,describeSyntheticV2};
