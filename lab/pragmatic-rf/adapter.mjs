// SPDX-License-Identifier: GPL-2.0-only
// Offline parsed JSON only; no wire/security parser, production RPC or action.
function uint(x){return Number.isSafeInteger(x)&&x>=0}

function mac(x){return typeof x==="string"&&/^(?:[0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(x)}

// Zero and group addresses cannot bind a receiver/target RF identity.
function bssidIdentity(x){return mac(x)&&x.toLowerCase()!=="00:00:00:00:00:00"&&(parseInt(x.slice(0,2),16)&1)===0}

// Exact primary-frequency subset used by frozen r24 telemetry.h; not a general regulatory table.
function reportPrimaryFreq(m){
 const op=m?.["op-class"],ch=m?.channel;
 if(!uint(op)||!uint(ch))return 0;
 if(op===81&&ch>=1&&ch<=13)return 2407+5*ch;
 if(op===82&&ch===14)return 2484;
 if(((op===115&&ch>=36&&ch<=48)||(op===118&&ch>=52&&ch<=64)||(op===121&&ch>=100&&ch<=140))&&ch%4===0)return 5000+5*ch;
 if((op===124||op===125)&&ch>=149&&ch<=(op===124?161:165)&&(ch-149)%4===0)return 5000+5*ch;
 return 0;
}

function band(f){return Number.isInteger(f)&&((f>=2412&&f<=2472&&(f-2412)%5===0)||f===2484)?2:Number.isInteger(f)&&f>=5180&&f<=5885&&f%5===0?5:null}

function pageShape(p,q){
 if(!p||p.schema_version!==1||p.mode!=="observation_only"||!uint(p.monotonic_ms)||!uint(p.uplink_collection_ttl_ms)||!p.uplink_collection_ttl_ms||!uint(p.report_ttl_ms)||!p.report_ttl_ms||!p.pagination||p.pagination.consistency!=="live_best_effort"||p.pagination.bssid_filter_scope!=="uplink_ap_downlink_target_request_receiver"||!q||!["unfiltered","filtered","unknown"].includes(q.scope))return false;
 const z=p.pagination,l=z.limit_per_array;
 if(!uint(l)||l<1||l>32||!uint(z.requested_limit_per_array)||z.requested_limit_per_array<l||z.requested_limit_per_array>32||z.budget_limited!==(l<z.requested_limit_per_array))return false;
 for(const [k,rows] of [["uplink",p.uplink],["downlink",p.downlink],["requests",p.request_history?.requests]]){
  const x=z[k];if(!Array.isArray(rows)||rows.length>l||!x||!uint(x.offset)||x.offset>4294967295||x.returned!==rows.length||typeof x.has_more!=="boolean"||(x.has_more?(rows.length!==l||x.next_offset!==x.offset+rows.length):Object.hasOwn(x,"next_offset")))return false;
 }return true;
}

// Tie signatures consume scalars only, even for reports that cannot supply RCPI.
const scalarOrNull=value=>uint(value)?value:null;
function compatibleSummary(d){
 if(d.correlation_status!=="compatible")return false;
 if(Object.hasOwn(d,"correlation_candidates")&&d.correlation_candidates!==1)return false;
 if(Object.hasOwn(d,"compatible_request_id")&&(!uint(d.compatible_request_id)||d.compatible_request_id===0))return false;
 if(Object.hasOwn(d,"compatible_requested_mode")&&![0,1,2].includes(d.compatible_requested_mode))return false;
 if(Object.hasOwn(d,"pending_request_id_at_receive")||Object.hasOwn(d,"pending_request_outcome_current"))return false;
 return !Object.hasOwn(d,"compatible_request_sent_ms")||
  (uint(d.compatible_request_sent_ms)&&uint(d.received_ms)&&d.compatible_request_sent_ms<=d.received_ms&&d.received_ms-d.compatible_request_sent_ms<15000);
}

function adaptPage(p,q={scope:"unknown"}){
 const bad={valid:false,reason:"page_contract",action:false,authority:false,clients:[],reports:[],view:"unknown"};
 if(!pageShape(p,q))return bad;
 const now=p.monotonic_ms,pg=p.pagination,groups=new Map();
 const complete=k=>q.scope==="unfiltered"&&pg[k].offset===0&&!pg[k].has_more;
 const whole=complete("uplink"),completeDown=complete("downlink");
 const coverage=Object.fromEntries(["uplink","downlink","requests"].map(k=>[k,complete(k)?"complete_visible_page":"partial_or_filtered"]));
 for(const u of p.uplink){
  if(!u||!mac(u.mac)||!mac(u.bssid)||u.direction!=="uplink"||u.source!=="ap_station_signal"||!band(u.freq_mhz)||!uint(u.ap_context)||!u.ap_context||!uint(u.association_epoch)||u.steering_eligible!==false)return {...bad,reason:"uplink_identity"};
  const id=u.mac.toLowerCase(),bssid=u.bssid.toLowerCase();
  const fresh=u.collection_present===true&&u.collection_time_valid===true&&u.collection_fresh===true&&u.sample_age==="unknown"&&["nl80211_signal_avg","ap_event_signal"].includes(u.collection_source)&&Number.isInteger(u.collected_signal_dbm)&&u.collected_signal_dbm>=-127&&u.collected_signal_dbm<0&&uint(u.collected_ms)&&u.collected_ms<=now&&u.collection_age_ms===now-u.collected_ms&&now-u.collected_ms<p.uplink_collection_ttl_ms;
  const row={id,bssid,identityValid:bssidIdentity(id)&&bssidIdentity(bssid),band:band(u.freq_mhz),freq:u.freq_mhz,context:u.ap_context,epoch:u.association_epoch,signal:fresh?{dbm:u.collected_signal_dbm,source:u.collection_source,collectedMs:u.collected_ms,ageAtReadMs:u.collection_age_ms,rfAge:"unknown"}:null,signalReason:fresh?"recent_collection_at_read":"missing_stale_or_inconsistent_collection"};
  if(!groups.has(id))groups.set(id,[]);groups.get(id).push(row);
 }
 const clients=Array.from(groups,([id,links])=>({id,association:whole&&links.length===1?"unique_in_visible_page":links.length>1?"ambiguous":"partial_view",links}));
 const reports=[];
 for(const d of p.downlink){
  if(!d||!mac(d.mac)||!mac(d.receiver_bssid)||!mac(d.target_bssid)||d.direction!=="downlink"||!["beacon_report","link_report"].includes(d.source)||d.steering_eligible!==false)return {...bad,reason:"downlink_identity"};
  const id=d.mac.toLowerCase(),receiver=d.receiver_bssid.toLowerCase(),target=d.target_bssid.toLowerCase(),matches=groups.get(id)||[],u=matches.length===1?matches[0]:null;
  const num=Number.isInteger(d.rcpi_raw)&&d.rcpi_raw>0&&d.rcpi_raw<220&&d.rcpi_status==="in_range"&&Number.isInteger(d.rsni_raw)&&d.rsni_raw>0&&d.rsni_raw<254&&d.rsni_status==="in_range"&&d.standard_rcpi_dbm_x2===d.rcpi_raw-220&&d.standard_rsni_db_x2===d.rsni_raw-20;
  const time=d.receive_time_valid===true&&d.fresh===true&&uint(d.received_ms)&&d.received_ms<=now&&d.receive_age_ms===now-d.received_ms&&now-d.received_ms<p.report_ttl_ms&&now-d.received_ms<5000&&uint(d.last_received_ms)&&d.last_received_ms===d.received_ms&&d.last_receive_age_ms===d.receive_age_ms;
  const quality=d.quality?.status==="reference_candidate"&&Array.isArray(d.quality.limitations)&&!d.quality.limitations.length&&d.quality.calibration==="uncalibrated"&&d.quality.rf_sample_age==="unknown"&&d.quality.association_context_matches===true&&d.quality.association_invalidated===false&&d.quality.receiver_connected_at_receive===true&&d.quality.receiver_connected_now===true;
  const bound=whole&&u&&u.bssid===receiver&&u.context===d.receiver_context_at_receive&&u.context===d.receiver_context_current&&u.epoch===d.association_epoch_at_receive&&u.epoch===d.association_epoch_current&&u.freq===d.receiver_freq_at_receive_mhz&&u.freq===d.receiver_freq_current_mhz&&uint(d.target_context_at_receive)&&d.target_context_at_receive>0&&d.target_context_at_receive===d.target_context_current&&d.target_freq_at_receive_mhz===d.target_freq_current_mhz;
  // Frozen quality.c requires present nonzero start-time, present duration, and compatible local-request status.
  // Only exact safe integers in parsed JSON can be inspected; no attestation of the request.
  const qualityMetadata=uint(d.report_metadata?.["start-time"])&&d.report_metadata["start-time"]>0&&uint(d.report_metadata?.duration)&&d.report_metadata.duration<=65535&&compatibleSummary(d)&&[["report-info",255],["antenna-id",255],["parent-tsf",65535]].every(([k,max])=>!Object.hasOwn(d.report_metadata,k)||uint(d.report_metadata[k])&&d.report_metadata[k]<=max);
  const targetOk=qualityMetadata&&d.source==="beacon_report"&&bssidIdentity(receiver)&&bssidIdentity(target)&&target!==receiver&&band(d.target_freq_current_mhz)!==null&&u&&band(d.target_freq_current_mhz)!==u.band&&d.report_frequency_status==="matches_ap_at_receive"&&d.report_primary_freq_mhz===d.target_freq_current_mhz&&d.metadata_status==="partial_or_present"&&d.report_metadata?.["rep-mode"]===0&&d.report_late===false&&d.report_incapable===false&&d.report_refused===false;
  const usable=Boolean(completeDown&&bssidIdentity(id)&&d.target_freq_mhz===d.target_freq_at_receive_mhz&&reportPrimaryFreq(d.report_metadata)===d.report_primary_freq_mhz&&num&&time&&quality&&bound&&targetOk&&d.possible_repeat===false&&d.possible_repeat_count===0&&d.correlation==="unverified"&&d.correlation_verified===false);
  reports.push({id,receiver,target,source:d.source,receivedMs:uint(d.received_ms)?d.received_ms:null,receiverContext:scalarOrNull(d.receiver_context_at_receive),receiverEpoch:scalarOrNull(d.association_epoch_at_receive),receiverFreq:scalarOrNull(d.receiver_freq_at_receive_mhz),targetContext:scalarOrNull(d.target_context_at_receive),targetFreq:scalarOrNull(d.target_freq_at_receive_mhz),rcpiRaw:uint(d.rcpi_raw)&&d.rcpi_raw<=255?d.rcpi_raw:null,rsniRaw:uint(d.rsni_raw)&&d.rsni_raw<=255?d.rsni_raw:null,quality:d.quality?.status==="reference_candidate"?"reference_candidate":"limited_or_unknown",targetEvidence:usable?"recent_report_unverified":"unknown",targetDbm:usable?(d.rcpi_raw-220)/2:null,rfAge:"unknown"});
 }
 return {valid:true,action:false,authority:false,view:whole?"visible_single_page":"partial_or_filtered",atMs:now,coverage,clients,reports};
}

function roster(expected,nodes){
 if(!Array.isArray(expected)||!expected.length||expected.length>16||!nodes||typeof nodes!=="object"||Array.isArray(nodes)||Object.keys(nodes).length>16)return {status:"unknown",channels:[],authority:false};
 const seen=new Set(),duplicates=new Set(),channels=[];
 for(const [name,n] of Object.entries(nodes)){
  if(!n||!mac(n.bssid)||!band(n.freq))return {status:"unknown",channels:[],authority:false};
  const id=n.bssid.toLowerCase(),validIdentity=bssidIdentity(id)&&!seen.has(id);if(seen.has(id))duplicates.add(id);seen.add(id);
  channels.push({name,bssid:id,freq:n.freq,validIdentity,load:uint(n.load)&&n.load<=100?n.load:null,noise:Number.isInteger(n.noise)&&n.noise>=-127&&n.noise<0?n.noise:null,age:"unknown",validity:"legacy_unverified"});
 }
 for(const c of channels)if(duplicates.has(c.bssid))c.validIdentity=false;
 if(channels.some(x=>!x.validIdentity)||expected.some(x=>!x||typeof x.name!=="string"||!bssidIdentity(x.bssid)||!band(x.freq))||new Set(expected.map(x=>x.bssid.toLowerCase())).size!==expected.length||new Set(expected.map(x=>x.name)).size!==expected.length)return {status:"unknown",channels,authority:false};
 const match=expected.length===channels.length&&expected.every(e=>channels.some(c=>e.name===c.name&&e.bssid.toLowerCase()===c.bssid&&e.freq===c.freq));
 return {status:match?"match_observed":"mismatch_observed",channels,authority:false};
}

function capabilities(c){
 const flag=k=>typeof c?.[k]==="boolean"?c[k]:null,modes=c?.["beacon-measurement-modes"],b=c?.["bss-transition-response"];
 return {btm:flag("bss-transition-management"),linkMeasurement:flag("link-measurement"),mbo:flag("multi-band-operation"),beaconModes:Array.isArray(modes)&&modes.length<=3&&new Set(modes).size===modes.length&&modes.every(x=>["PASSIVE","ACTIVE","TABLE"].includes(x))?modes.slice():null,btmResponse:b&&uint(b.age)&&b.age>0&&uint(b["status-code"])&&b["status-code"]<=255?{code:b["status-code"],ageAtReadMs:b.age,correlation:"unverified",transfer:"unknown"}:null};
}

// Resolve an entire equal-clock group before updating history. Invalid members
// poison that group, not merely the array prefix preceding them.
function track(frames,id){
 const unavailable={pattern:"unknown",changes:0,history:[],action:false,continuity:"not_proven",coverage:{usableReads:0,spanMs:null,capacityLimited:false,breakReason:"invalid_input"}};
 if(!Array.isArray(frames)||frames.length>256||!bssidIdentity(id))return unavailable;
 id=id.toLowerCase();let segment=null,last=-1,prior=null,history=[],usableReads=0,firstRead=null,lastRead=null,capacityLimited=false,breakReason="start_of_window";
 const reset=why=>{prior=null;history=[];usableReads=0;firstRead=null;lastRead=null;capacityLimited=false;breakReason=why};
 const clock=f=>f&&typeof f.segment==="string"&&f.segment&&uint(f.page?.monotonic_ms);
 for(let i=0;i<frames.length;){
  const f=frames[i++];
  if(!clock(f)){reset("invalid_frame");segment=null;last=-1;continue}
  const at=f.page.monotonic_ms,group=[f];
  while(i<frames.length&&clock(frames[i])&&frames[i].segment===f.segment&&frames[i].page.monotonic_ms===at)group.push(frames[i++]);
  if(f.segment!==segment){reset(segment===null?"start_of_window":"segment_changed");segment=f.segment;last=-1}
  if(at<last){reset("clock_reversed");last=-1}
  const views=group.map(x=>x.query?adaptPage(x.page,x.query):null);
  if(views.some(x=>!x?.valid)){reset(views.some(x=>x===null)?"invalid_frame":"invalid_page");last=at;continue}
  const links=views.map(x=>{const c=x.clients.find(y=>y.id===id);return c?.association==="unique_in_visible_page"?c.links[0]:null});
  const keys=links.map(u=>u?JSON.stringify([u.bssid,u.freq,u.context,u.epoch]):null);
  if(new Set(keys).size!==1){reset("equal_clock_association_conflict");last=at;continue}
  const u=links[0];
  if(!u){reset("association_or_view_unknown");last=at;continue}
  if(last>=0&&at-last>5000)reset("capture_gap");
  if(prior&&prior.band===u.band&&(prior.bssid!==u.bssid||prior.context!==u.context||prior.epoch!==u.epoch||prior.freq!==u.freq))reset("same_band_context_changed");
  last=at;usableReads++;firstRead??=at;lastRead=at;
  if(!prior||prior.band!==u.band)history.push({band:u.band,observedAtMs:at});
  prior=u;history=history.filter(x=>at-x.observedAtMs<=60000);
  if(history.length>32){capacityLimited=true;history=history.slice(-32)}
  if(!history.length)history.push({band:u.band,observedAtMs:at});
 }
 return {pattern:history.length>=3?"band_roundtrip_observed":history.length?"no_roundtrip_observed":"unknown",changes:Math.max(0,history.length-1),history,action:false,continuity:"not_proven",coverage:{usableReads,spanMs:firstRead===null?null:lastRead-firstRead,capacityLimited,breakReason}};
}
export {bssidIdentity as individualAddress,reportPrimaryFreq,adaptPage,roster,capabilities,track};
