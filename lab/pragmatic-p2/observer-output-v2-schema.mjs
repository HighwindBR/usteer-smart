// SPDX-License-Identifier: GPL-2.0-only
// Executable closed projection schema for parsed JSON; not an external wire/security parser.
const object=x=>x!==null&&typeof x==='object'&&!Array.isArray(x);
const keys=(x,expected)=>object(x)&&Object.keys(x).length===expected.length&&expected.every(k=>Object.hasOwn(x,k));
const one=(x,a)=>a.includes(x);
const int=(x,a,b)=>Number.isSafeInteger(x)&&x>=a&&x<=b;
const bool=x=>typeof x==='boolean';
const proxy=x=>Number.isFinite(x)&&x>=-127&&x<0;
const frequency=x=>Number.isInteger(x)&&((x>=2412&&x<=2472&&(x-2412)%5===0)||x===2484||(x>=5180&&x<=5885&&x%5===0));
const nullOr=(x,f)=>x===null||f(x);
const historicalLimits=['no_current_rf_age','no_comparable_calibrated_pair','no_atomic_join','no_continuity_proof','no_operational_retention_qualification'];
const syntheticLimits=['synthetic_only','not_client_diagnostic','not_promoted','no_calibrated_probability','no_policy_benefit_demonstrated'];
const sameList=(x,y)=>Array.isArray(x)&&x.length===y.length&&x.every((v,i)=>v===y[i]);
const pair=x=>keys(x,['associatedProxyDb','alternativeProxyDb'])&&proxy(x.associatedProxyDb)&&proxy(x.alternativeProxyDb);
const failureReasons=['invalid_or_missing_input','invalid_envelope','wrong_client','repeated_or_reversed_tick','older_provenance','band_generation_mismatch','invalid_or_not_fresh_pair'];
function pred(p,h,valid){
 if(!keys(p,['status','reason','reference','trend','horizonTicks','unit','rfAge','confidenceProbability','policy','decisionTarget'])||p.rfAge!=='unknown'||p.confidenceProbability!==null||p.policy!=='not_evaluated'||p.decisionTarget!==null)return false;
 if(h||!valid)return p.status==='abstain'&&(h?p.reason==='historical_not_comparable':one(p.reason,failureReasons))&&p.reference===null&&p.trend===null&&p.horizonTicks===null&&p.unit===null;
 if(!pair(p.reference)||p.horizonTicks!==3||p.unit!=='synthetic_proxy_dB')return false;
 return p.status==='reference_only'?p.trend===null&&one(p.reason,['insufficient_consecutive_pairs','unstable_or_out_of_range']):p.status==='experimental_trend'&&pair(p.trend)&&p.reason==='heuristic_trend';
}
const unknownLink=(x,unit,direction)=>keys(x,['status','value','reason','rfAge','unit','direction'])&&x.status==='unknown'&&x.value===null&&x.reason==='not_exposed_by_r24'&&x.rfAge==='unknown'&&x.unit===unit&&x.direction===direction;
function metadata(m){
 if(!keys(m,['relation','collectionAge','roster','channels','capabilities','capabilityStatus','timeReference'])||m.relation!=='separate_non_atomic_observation'||m.collectionAge!=='unknown'||m.timeReference!=='separate_read_not_joined'||!one(m.roster,['unknown','match_observed','mismatch_observed'])||!Array.isArray(m.channels)||m.channels.length>16)return false;
 if(!m.channels.every(x=>keys(x,['frequencyMHz','identityValid','legacyLoad','legacyNoiseDbm','collectionAge','validity','validatedOccupationPercent'])&&frequency(x.frequencyMHz)&&bool(x.identityValid)&&nullOr(x.legacyLoad,v=>int(v,0,100))&&nullOr(x.legacyNoiseDbm,v=>int(v,-127,-1))&&x.collectionAge==='unknown'&&x.validity==='legacy_unverified'&&x.validatedOccupationPercent===null))return false;
 if(m.roster==='match_observed'&&!m.channels.length||m.roster!=='unknown'&&m.channels.some(x=>!x.identityValid))return false;
 const c=m.capabilities;
 if(m.capabilityStatus==='not_provided')return c===null&&m.roster==='unknown'&&m.channels.length===0;
 if(c===null)return m.capabilityStatus==='absent_invalid_or_ambiguous';
 if(m.capabilityStatus!=='single_declared_key'||!keys(c,['btm','linkMeasurement','mbo','beaconModes','btmResponse'])||![c.btm,c.linkMeasurement,c.mbo].every(x=>nullOr(x,bool))||!nullOr(c.beaconModes,v=>Array.isArray(v)&&v.length<=3&&new Set(v).size===v.length&&v.every(x=>one(x,['PASSIVE','ACTIVE','TABLE']))))return false;
 return nullOr(c.btmResponse,b=>keys(b,['code','ageAtReadMs','correlation','transfer'])&&int(b.code,0,255)&&int(b.ageAtReadMs,1,Number.MAX_SAFE_INTEGER)&&b.correlation==='unverified'&&b.transfer==='unknown');
}
function stability(s,tie,measurements){
 if(!keys(s,['pattern','observedChanges','continuity','countMeaning','coverage'])||s.continuity!=='not_proven'||s.countMeaning!=='observed_lower_bound_not_continuous')return false;
 const c=s.coverage;
 if(!keys(c,['usableReads','spanMs','capacityLimited','breakReason','windowDiscardedFrames','windowBoundary'])||!int(c.usableReads,0,256)||!nullOr(c.spanMs,x=>int(x,0,60000))||!bool(c.capacityLimited)||!int(c.windowDiscardedFrames,0,255)||!one(c.windowBoundary,['input_start','bounded_suffix'])||!one(c.breakReason,['start_of_window','invalid_frame','invalid_page','association_or_view_unknown','equal_clock_association_conflict','capture_gap','same_band_context_changed']))return false;
 const {usableReads:n,windowDiscardedFrames:discarded,spanMs,breakReason:reason}=c;
 if((n===0)!==(spanMs===null)||(discarded===0)!==(c.windowBoundary==='input_start'))return false;
 // A visible contradiction at the last clock needs at least two pages.
 // With zero useful reads, that final group already accounts for the break.
 const priorBreak=n>0&&reason!=='start_of_window';
 const prefix=priorBreak?(reason==='equal_clock_association_conflict'?2:1):0;
 const available=256-discarded-Math.max(n,1)-Number(tie);
 if(available<prefix)return false;
 if(n===0)return s.pattern==='unknown'&&s.observedChanges===null&&!c.capacityLimited;
 const elapsedBefore=priorBreak?(reason==='capture_gap'?5001:1):0;
 if(spanMs<n-1||spanMs>Math.min(60000-elapsedBefore,5000*(n-1)))return false;
 if(c.capacityLimited&&(n<33||s.observedChanges!==31))return false;
 if(!one(s.pattern,['band_roundtrip_observed','no_roundtrip_observed'])||!int(s.observedChanges,0,31)||s.observedChanges>=n||(s.pattern==='band_roundtrip_observed')!==(s.observedChanges>=2))return false;
 if(!measurements.signal&&!measurements.alternative)return true;
 // Minimum actual transition count (saturation is a lower bound).
 const k=c.capacityLimited?32:s.observedChanges;
 // Latest possible same-band reading before final, maximizing over placements.
 const j=k<n-1?n-2:n-3;
 const internal=j>=0&&(!measurements.alternative||Math.max(n-1-j,spanMs-5000*j)<5000);
 if(internal)return true;
 if(!priorBreak)return false;
 // Necessary minimum retained prefix cost, shared by both measurement types.
 let frames=2, age=1;
 switch(reason){
  case 'capture_gap': frames=1;age=5001;break;
  case 'association_or_view_unknown': age=2;break;
  case 'same_band_context_changed':
   // If at least one return is possible the previous group can match the
   // final association. Otherwise a separate earlier clock is necessary.
   if(k>=2&&k%2===0){frames=1;age=1}else age=2;
   break;
 }
 return available>=frames&&spanMs+age<=60000&&(!measurements.alternative||spanMs+age<5000);
}
function observation(o,version){
 if(!keys(o,['queryScope','coverage','pageView','association','radioIdentity','bandGHz','signal','signalLevel','signalLevelMeaning','stability','alternative','temporal','link','metadata','retention',...(version===3?['measurementConflicts']:[])]))return false;
 const c=o.coverage,t=o.temporal,s=o.signal,a=o.alternative;
 if(!one(o.queryScope,['unfiltered','filtered','unknown'])||!keys(c,['uplink','downlink','requests'])||!Object.values(c).every(x=>one(x,['complete_visible_page','partial_or_filtered','unknown']))||!one(o.pageView,['visible_single_page','partial_or_filtered','unknown']))return false;
 if(!keys(t,['status','associationConflict','signalConflict','alternativeConflict'])||!one(t.status,['no_equal_clock_conflict_observed','equal_clock_conflict'])||![t.associationConflict,t.signalConflict,t.alternativeConflict].every(bool))return false;
 const anyTie=t.associationConflict||t.signalConflict||t.alternativeConflict||Object.values(c).includes('unknown');
 if(anyTie!==(t.status==='equal_clock_conflict'))return false;
 // Unknown downlink coverage is produced only by differing final-page coverage;
 // that dimension participates in the alternative signature itself.
 if(c.downlink==='unknown'&&!t.alternativeConflict)return false;
 if(o.queryScope==='filtered'&&Object.values(c).some(x=>x!=='partial_or_filtered'))return false;
 // Only a complete uplink page supplies an attributable signal signature.
 // Partial downlink pages can still have different report signatures.
 if(c.uplink==='partial_or_filtered'&&t.signalConflict)return false;
 const m=version===3?o.measurementConflicts:{signal:false,alternative:false};
 if(version===3&&(!keys(m,['scope','signal','alternative'])||m.scope!=='bounded_suffix_usable_measurements_only'||!bool(m.signal)||!bool(m.alternative)))return false;
 if(!one(o.association,['equal_clock_conflict','partial_or_filtered','not_seen_visible_page','unique_visible_page','ambiguous_visible_page'])||!one(o.radioIdentity,['individual_address_format_only','invalid_or_placeholder','unknown'])||!one(o.bandGHz,[null,2.4,5]))return false;
 const unique=o.association==='unique_visible_page',identity=o.radioIdentity==='individual_address_format_only';
 if(!t.associationConflict&&t.signalConflict&&(!unique||!identity))return false;
 if(m.signal&&(!unique||!identity||t.signalConflict||t.associationConflict))return false;
 if(m.alternative&&(!unique||!identity||t.alternativeConflict||t.associationConflict||c.downlink!=='complete_visible_page'))return false;
 if((o.association==='equal_clock_conflict')!==t.associationConflict||(o.pageView==='unknown')!==t.associationConflict||unique!==(o.bandGHz!==null)||unique===(o.radioIdentity==='unknown'))return false;
 if(o.queryScope!=='unfiltered'&&Object.values(c).includes('complete_visible_page'))return false;
 if(!t.associationConflict){
  const complete=c.uplink==='complete_visible_page';
  if(c.uplink==='unknown'||complete!==(o.pageView==='visible_single_page')||complete===(o.association==='partial_or_filtered'))return false;
 }
 if(unique&&(c.uplink!=='complete_visible_page'||o.pageView!=='visible_single_page'||o.queryScope!=='unfiltered'))return false;
 if(!keys(s,['status','value','unit','direction','reason','source','collectionAgeMs','rfAge'])||s.unit!=='dBm'||s.direction!=='client_to_ap'||s.rfAge!=='unknown'||o.signalLevelMeaning!=='illustrative_rssi_only_not_link_health')return false;
 if(s.status==='observed'){
  if(!unique||!identity||t.signalConflict||t.associationConflict||!int(s.value,-127,-1)||!one(s.source,['nl80211_signal_avg','ap_event_signal'])||!int(s.collectionAgeMs,0,Number.MAX_SAFE_INTEGER-1)||s.reason!=='collection_at_page_read'||o.signalLevel!==(s.value<=-75?'low_observed_rssi':s.value>=-60?'higher_observed_rssi':'intermediate_observed_rssi'))return false;
 }else if(s.status!=='unknown'||s.value!==null||s.source!==null||s.collectionAgeMs!==null||o.signalLevel!=='unknown' )return false;
 const expectedSignal=t.associationConflict?'equal_clock_association_conflict':t.signalConflict?'equal_clock_signal_conflict':!unique?o.association:!identity?'radio_identity_unknown':m.signal?'conflicting_collection_in_window':s.status==='observed'?'collection_at_page_read':'no_unique_recent_collection';
 if(s.reason!==expectedSignal||m.signal&&s.status!=='unknown')return false;
 if(!keys(a,['status','rcpiDbm','rfAge','direction','reason'])||a.rfAge!=='unknown'||a.direction!=='ap_to_client')return false;
 if(a.status==='recent_unverified_report'){
  if(!unique||!identity||t.associationConflict||t.alternativeConflict||c.downlink!=='complete_visible_page'||!Number.isFinite(a.rcpiDbm)||a.rcpiDbm<=-110||a.rcpiDbm>=0||!Number.isInteger(a.rcpiDbm*2)||a.reason!=='not_current_target_signal')return false;
 }else if(a.status!=='unknown'||a.rcpiDbm!==null )return false;
 const expectedAlternative=t.associationConflict?'equal_clock_association_conflict':t.alternativeConflict?'equal_clock_alternative_conflict':!unique?'association_or_view_unknown':!identity?'radio_identity_unknown':c.downlink!=='complete_visible_page'?'downlink_coverage_incomplete':m.alternative?'conflicting_reception_in_window':a.status==='recent_unverified_report'?'not_current_target_signal':null;
 if(expectedAlternative!==null?a.reason!==expectedAlternative:!one(a.reason,['multiple_usable_reports','no_usable_report']))return false;
 if(m.alternative&&a.status!=='unknown')return false;
 if(!stability(o.stability,anyTie,m)||unique!==(o.stability.coverage.usableReads>0))return false;
 if(t.associationConflict&&o.stability.coverage.breakReason!=='equal_clock_association_conflict')return false;
 if(!unique&&!t.associationConflict&&o.stability.coverage.breakReason!=='association_or_view_unknown')return false;
 const l=o.link,r=o.retention;
 return keys(l,['txPhy','rxPhy','retries'])&&unknownLink(l.txPhy,'Mbit/s','ap_to_client')&&unknownLink(l.rxPhy,'Mbit/s','client_to_ap')&&unknownLink(l.retries,'driver_counter_delta','ap_to_client')&&metadata(o.metadata)&&keys(r,['inputFramesMax','windowMs','storage','identity','continuity'])&&r.inputFramesMax===256&&r.windowMs===60000&&r.storage==='none'&&r.identity==='caller_local_only'&&r.continuity==='not_proven';
}
function validateOutput(x,version){
 if(!keys(x,['contract','version','scope','action','authority','operationalStatus','strictAuthority','kind','origin','timeReference','sourceAssurance','binding','limitations','inputStatus','inputReason','observation','prediction'])||x.contract!==('pragmatic_observer_output_v'+version)||x.version!==version||x.scope!=='offline_lab'||x.action!==false||x.authority!==false||x.operationalStatus!=='not_qualified'||x.strictAuthority!=='WAIT_AUTHORITY'||x.sourceAssurance!=='caller_declared_not_attested'||!one(x.kind,['historical_description','synthetic_forecast'])||!one(x.inputStatus,['parsed_projection','unavailable_or_invalid']))return false;
 const h=x.kind==='historical_description',valid=x.inputStatus==='parsed_projection';
 if(x.origin!==(h?'unattested_capture':'declared_synthetic_experiment')||x.timeReference!==(h?'capture_read_not_now':'synthetic_tick')||x.binding!==(h?'caller_local_request_only':'none')||!sameList(x.limitations,h?historicalLimits:syntheticLimits)||!pred(x.prediction,h,valid))return false;
 if(!valid)return x.observation===null&&(h?one(x.inputReason,['invalid_or_missing_input','invalid_station_identity','invalid_or_missing_frame','invalid_or_conflicting_page']):x.inputReason===x.prediction.reason);
 return h?x.inputReason==='validated_visible_page_not_live'&&observation(x.observation,version):x.inputReason==='synthetic_only'&&x.observation===null;
}
const validateOutputV2=x=>validateOutput(x,2);
const validateOutputV3=x=>validateOutput(x,3);
function readOutput(x,version){
 if(!validateOutput(x,version))throw new TypeError('unsupported or inconsistent pragmatic_observer_output_v'+version);
 // Local consumer gets an isolated immutable parsed projection, not caller-owned data.
 const freeze=v=>{if(v&&typeof v==='object'){Object.values(v).forEach(freeze);Object.freeze(v)}return v};
 return freeze(structuredClone(x));
}
const readOutputV2=x=>readOutput(x,2);
const readOutputV3=x=>readOutput(x,3);
export {validateOutputV2,readOutputV2,validateOutputV3,readOutputV3};
