// SPDX-License-Identifier: GPL-2.0-only
// Offline value-level diagnostics for explicitly decoded synthetic attributes. No netlink, RPC or action.
import {individualAddress} from './adapter.mjs';
function safe(x){return Number.isSafeInteger(x)&&x>=0}

function u32(x){return safe(x)&&x<=4294967295}

function u64(x){return typeof x==="string"&&/^(0|[1-9][0-9]{0,19})$/.test(x)&&BigInt(x)<=18446744073709551615n?BigInt(x):null}

function token(x){return typeof x==="string"&&/^[a-zA-Z0-9_.:-]{1,64}$/.test(x)}

function freq(x){return Number.isInteger(x)&&((x>=2412&&x<=2472&&(x-2412)%5===0)||x===2484||(x>=5180&&x<=5885&&x%5===0))}

function unknown(reason,unit,direction){return {status:"unknown",value:null,reason,unit,direction}}

function metric(value,unit,direction,source,age,reason="collected_value"){return {status:"observed",value,unit,direction,source,collectionAgeMs:age,rfAge:"unknown",reason}}

function validEnvelope(s,kind,now){
 return !!(s&&s.kind===kind&&token(s.segment)&&token(s.stream)&&u32(s.ifindex)&&s.ifindex>0&&freq(s.frequency)&&safe(s.context)&&s.context>0&&safe(s.collectedMs)&&safe(now)&&s.collectedMs<=now&&now-s.collectedMs<5000&&s.complete===true&&s.attrs&&typeof s.attrs==="object"&&!Array.isArray(s.attrs)&&(kind!=="station"||(token(s.client)&&safe(s.epoch)&&s.epoch>0&&["wed","non_wed","unknown"].includes(s.counterMode))));
}

function pairReason(p,c,kind,now){
 if(!validEnvelope(c,kind,now))return "current_missing_stale_or_invalid";
 if(!validEnvelope(p,kind,now))return "baseline_missing_stale_or_invalid";
 if(p.segment!==c.segment||p.stream!==c.stream||p.ifindex!==c.ifindex||p.frequency!==c.frequency||p.context!==c.context||(kind==="station"&&(p.client!==c.client||p.epoch!==c.epoch||p.counterMode!==c.counterMode)))return "context_changed";
 if(c.collectedMs<=p.collectedMs)return "repeated_or_reversed_collection";
 return null;
}

function rate(x){
 // Values of already-decoded nested RATE_INFO attributes; 100 kbit/s.
 if(!x||typeof x!=="object"||Array.isArray(x))return null;
 const has32=Object.hasOwn(x,"BITRATE32"),has16=Object.hasOwn(x,"BITRATE");
 if(!has32&&!has16)return null;
 if(has32&&(!u32(x.BITRATE32)||x.BITRATE32===0))return null;
 if(has16&&(!u32(x.BITRATE)||x.BITRATE===0||x.BITRATE>65535))return null;
 if(has32&&has16&&x.BITRATE32!==x.BITRATE)return null;
 return (has32?x.BITRATE32:x.BITRATE)/10;
}

function station(p,c,now){
 const valid=validEnvelope(c,"station",now),a=valid?c.attrs:{},age=valid?now-c.collectedMs:null,src="nl80211_GET_STATION_decoded";
 const field=(v,unit,dir)=>valid&&v!==null?metric(v,unit,dir,src,age):unknown(valid?"absent_or_invalid":"current_missing_stale_or_invalid",unit,dir);
 const raw={},delta={},reason=pairReason(p,c,"station",now);
 for(const k of ["TX_RETRIES","TX_FAILED","TX_PACKETS","RX_PACKETS"]){
  const dir=k==="RX_PACKETS"?"client_to_ap":"ap_to_client";
  raw[k]=field(u32(a[k])?a[k]:null,"driver_counter",dir);
  const before=p?.attrs?.[k],after=a[k];
  const why=reason||(!u32(before)||!u32(after)?"absent_or_invalid":after<before?"counter_reset_or_wrap":null);
  delta[k]=why?unknown(why,"driver_counter_delta",dir):metric(after-before,"driver_counter_delta",dir,src,age,after===before?"no_counter_increment":"counter_increment");
 }
 // WED paths and units have not been qualified; no terminal loss or retry percentage.
 return {txPhy:field(rate(a.TX_BITRATE),"Mbit/s","ap_to_client"),rxPhy:field(rate(a.RX_BITRATE),"Mbit/s","client_to_ap"),inactive:field(u32(a.INACTIVE_TIME)?a.INACTIVE_TIME:null,"ms","station_activity"),raw,delta,intervalMs:reason?null:c.collectedMs-p.collectedMs,counterMode:valid?c.counterMode:"unknown",terminalLoss:unknown("driver_semantics_unqualified","percent","ap_to_client"),throughput:unknown("phy_rate_is_not_goodput","Mbit/s","unknown"),action:false,authority:false};
}

function survey(p,c,now){
 const valid=validEnvelope(c,"survey",now),a=valid?c.attrs:{},age=valid?now-c.collectedMs:null,src="nl80211_GET_SURVEY_decoded";
 const noise=valid&&a.IN_USE===true&&Number.isInteger(a.NOISE)&&a.NOISE>=-127&&a.NOISE<0?metric(a.NOISE,"dBm","channel",src,age):unknown("missing_invalid_or_not_in_use","dBm","channel");
 const raw={};for(const k of ["TIME","TIME_BUSY","TIME_TX","TIME_RX"]){const v=u64(a[k]);raw[k]=v===null?unknown("absent_or_invalid","ms","channel"):metric(v.toString(),"ms","channel",src,age);}
 let reason=pairReason(p,c,"survey",now);
 if(!reason&&(p.attrs.IN_USE!==true||a.IN_USE!==true))reason="channel_not_confirmed_in_use";
 // Only a caller-declared common-origin synthetic counter model permits a ratio.
 // Real driver origin and continuity are not established by decoded values.
 if(!reason&&(p.counterBasis!=="synthetic_common_origin"||c.counterBasis!=="synthetic_common_origin"))reason="counter_basis_unqualified";
 const dt=k=>{const x=u64(p?.attrs?.[k]),y=u64(a[k]);return x===null||y===null||y<x?null:y-x};
 const total=reason?null:dt("TIME"),busy=reason?null:dt("TIME_BUSY");
 if(!reason&&(total===null||busy===null))reason="absent_invalid_reset_or_wrap";
 if(!reason&&total===0n)reason="zero_active_delta";
 if(!reason&&busy>total)reason="busy_exceeds_active";
 if(!reason&&[p.attrs,a].some(z=>u64(z.TIME_BUSY)>u64(z.TIME)))reason="busy_absolute_exceeds_active";
 if(!reason&&total>BigInt(c.collectedMs-p.collectedMs+1000))reason="active_delta_exceeds_collection_interval_tolerance";
 const pct=(x)=>Number(x*10000n/total)/100;
 const occupation=reason?unknown(reason,"percent","channel"):metric(pct(busy),"percent","channel",src,age,"busy_delta_over_active_delta");
 const component=k=>{if(reason)return unknown(reason,"percent","channel");const d=dt(k);return d===null||d>total||[p.attrs,a].some(z=>u64(z[k])>u64(z.TIME))?unknown("absent_invalid_or_inconsistent_delta","percent","channel"):metric(pct(d),"percent","channel",src,age,"component_delta_over_active_delta");};
 return {frequencyMHz:valid?c.frequency:null,counterBasis:valid&&c.counterBasis==="synthetic_common_origin"?"caller_declared_synthetic_common_origin":"unqualified",noise,raw,occupation,tx:component("TIME_TX"),rx:component("TIME_RX"),intervalMs:reason?null:c.collectedMs-p.collectedMs,interference:unknown("busy_time_not_interference_attribution","percent","channel"),action:false,authority:false};
}

function describe(adapterResult,clientId,history){
 const c=individualAddress(clientId)&&adapterResult?.valid===true&&adapterResult.view==="visible_single_page"?adapterResult.clients?.find(x=>x.id===clientId):null;
 const u=c?.association==="unique_in_visible_page"&&c.links?.length===1?c.links[0]:null;
 // A placeholder AP may still describe the visible band, never attributable RSSI.
 const sig=u&&individualAddress(u.bssid)?u.signal:null;
 const signal=sig&&Number.isInteger(sig.dbm)&&sig.dbm>=-127&&sig.dbm<0?metric(sig.dbm,"dBm","client_to_ap",sig.source,sig.ageAtReadMs,"collection_at_page_read"):unknown("no_unique_recent_collection","dBm","client_to_ap");
 const coverage=adapterResult?.coverage??{uplink:"unknown",downlink:"unknown",requests:"unknown"};
 const reports=u&&coverage.downlink==="complete_visible_page"?adapterResult.reports.filter(x=>x.id===clientId&&x.targetEvidence==="recent_report_unverified"):[];
 const alternativeReason=!u?"association_or_view_unknown":!individualAddress(u.bssid)?"radio_identity_unknown":coverage.downlink!=="complete_visible_page"?"downlink_coverage_incomplete":reports.length>1?"multiple_usable_reports":reports.length===1?"not_current_target_signal":"no_usable_report";
 const unique=alternativeReason==="not_current_target_signal";
 // No identifiers, BSSIDs, absolute timestamps, SSID or raw reports in diagnostic export.
 return {bandGHz:u?.band??null,signal,stability:{pattern:history?.pattern==="band_roundtrip_observed"?"band_roundtrip_observed":history?.pattern==="no_roundtrip_observed"?"no_roundtrip_observed":"unknown",observedChanges:["band_roundtrip_observed","no_roundtrip_observed"].includes(history?.pattern)&&safe(history?.changes)&&history.changes<=31?history.changes:null,continuity:"not_proven",countMeaning:"observed_lower_bound_not_continuous",coverage:history?.coverage?{...history.coverage}:{usableReads:0,spanMs:null,capacityLimited:false,breakReason:"unavailable"}},alternative:{status:unique?"recent_unverified_report":"unknown",rcpiDbm:unique?reports[0].targetDbm:null,rfAge:"unknown",direction:"ap_to_client",reason:alternativeReason,coverage:{...coverage}},action:false,authority:false};
}

function boundedFrames(frames){
 // Input belongs to caller, never persisted; return shallow window for existing track.
 if(!Array.isArray(frames)||frames.length>256||!frames.length)return [];
 const last=frames[frames.length-1];
 if(!token(last?.segment)||!safe(last?.page?.monotonic_ms))return [];
 let start=frames.length-1,prev=last.page.monotonic_ms;
 while(start>0){
  const f=frames[start-1],t=f?.page?.monotonic_ms;
  if(f?.segment!==last.segment||!safe(t)||t>prev||last.page.monotonic_ms-t>60000)break;
  prev=t;start--;
 }
 return frames.slice(start);
}
export {u64,rate,station,survey,describe,boundedFrames};
