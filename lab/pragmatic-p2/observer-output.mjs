// SPDX-License-Identifier: GPL-2.0-only
// P2.4 consumer projection: parsed offline inputs only, no wire parser or runtime authority.
import {report} from '../pragmatic-rf/report.mjs';
import {assessP1} from './p1-boundary.mjs';
import {forecastFactory} from './trend.mjs';
const mac=x=>typeof x==='string'&&/^(?:[0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(x);
const record=x=>x!==null&&typeof x==='object'&&!Array.isArray(x);
const base=()=>({contract:'pragmatic_observer_output_v1',version:1,scope:'offline_lab',action:false,authority:false,operationalStatus:'not_qualified',strictAuthority:'WAIT_AUTHORITY'});
const unknownPrediction=reason=>({status:'abstain',reason,reference:null,trend:null,horizonTicks:null,rfAge:'unknown',confidenceProbability:null,policy:'not_evaluated',target:null});
function describeHistorical(input){
 // Caller declares source type; this is not a trusted source attestation.
 const accepted=record(input)&&input.kind==='historical_p1'&&mac(input.clientId)&&Array.isArray(input.frames)&&input.frames.length<=256&&input.frames.length>0;
 const p=accepted?report(input.frames,input.clientId.toLowerCase(),input.metadata??null):null;
 const boundary=p?assessP1(p):null;
 return {...base(),kind:'historical_description',inputStatus:accepted&&p.pageView!=='unknown'?'parsed_projection':'unavailable_or_invalid',timeReference:'capture_read_not_now',sourceAssurance:'caller_declared_not_attested',observation:p?{
  pageView:p.pageView,bandGHz:p.current.bandGHz,signal:{...p.current.signal,rfAge:'unknown'},signalLevel:p.current.signalLevel,signalLevelMeaning:p.current.signalLevelMeaning,
  stability:{...p.current.stability},alternative:{...p.current.alternative},temporal:{...p.current.temporal},
  link:p.link,metadata:p.metadata,retention:p.retention
 }:null,prediction:unknownPrediction(boundary?.reason??'invalid_or_missing_input'),limitations:['no_current_rf_age','no_comparable_calibrated_pair','no_atomic_join','no_continuity_proof','no_operational_retention_qualification']};
}
function describeSynthetic(input){
 const unavailable=reason=>({...base(),kind:'synthetic_forecast',inputStatus:'unavailable_or_invalid',timeReference:'synthetic_tick',sourceAssurance:'caller_declared_not_attested',observation:null,prediction:unknownPrediction(reason),limitations:['synthetic_only','not_client_diagnostic','not_promoted']});
 if(!record(input)||input.kind!=='synthetic_forecast_experiment'||!Array.isArray(input.observations)||!input.observations.length||input.observations.length>120)return unavailable('invalid_or_missing_input');
 const f=forecastFactory();let last=null;
 for(const o of input.observations)last=f(o);
 if(!last?.baseline)return unavailable(last?.reason??'invalid_or_missing_input');
 return {...base(),kind:'synthetic_forecast',inputStatus:'parsed_projection',timeReference:'synthetic_tick',sourceAssurance:'caller_declared_not_attested',observation:null,
 prediction:{status:last.trend?'experimental_trend':'reference_only',reason:last.reason,reference:{...last.baseline},trend:last.trend?{...last.trend}:null,horizonTicks:last.horizon,unit:'synthetic_proxy_dB',rfAge:'unknown',confidenceProbability:null,policy:'not_evaluated',target:null},
 limitations:['synthetic_only','not_client_diagnostic','not_promoted','no_calibrated_probability','no_policy_benefit_demonstrated']};
}
export {describeHistorical,describeSynthetic};
