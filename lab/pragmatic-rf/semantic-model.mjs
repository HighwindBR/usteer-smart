// SPDX-License-Identifier: GPL-2.0-only
// Offline synthetic semantic demonstration. No RPC, no wire parsing, no integration.
function diagnose(input) {
  const unavailable = (reason) => ({current:"unknown",target:"unknown",pattern:"unknown",reason,action:false});
  const n = (x) => Number.isSafeInteger(x) && x >= 0;
  const band = (f) => Number.isInteger(f) && f >= 2412 && f <= 2484 ? 2 : Number.isInteger(f) && f >= 5180 && f <= 5825 ? 5 : 0;
  if (!input || !n(input.now) || !n(input.session) || !input.session ||
      !Array.isArray(input.rows) || input.rows.length > 16 ||
      !Array.isArray(input.history) || input.history.length > 16 ||
      !["match","mismatch","unknown"].includes(input.roster)) return unavailable("invalid");
  if (input.roster !== "match" || input.complete !== true) return unavailable("scope_or_view_incomplete");
  const {now,session,rows,history}=input;
  if (rows.length !== 1) return unavailable("association_not_unique");
  const r=rows[0];
  if (!r || !n(r.context) || !r.context || !n(r.epoch) ||
      r.session !== session || !band(r.freq) || r.connected !== true) return unavailable("association_invalid");
  const fresh=(t)=>n(t) && t<=now && now-t<5000;
  const current = r.present === true && fresh(r.collected) &&
      ["nl80211_signal_avg","ap_event_signal"].includes(r.source) &&
      Number.isInteger(r.dbm) && r.dbm>=-127 && r.dbm<0
      ? "recent_collection_rf_age_unknown" : "unknown";
  const t=input.target;
  let target="unknown";
  if(t && t.session===session && t.receiverContext===r.context &&
     t.epoch===r.epoch && t.source==="beacon_report" &&
     t.receiverFreq===r.freq && band(t.targetFreq) && band(t.targetFreq)!==band(r.freq) &&
     n(t.targetContext) && t.targetContext!==0 && t.targetContext===t.currentTargetContext &&
     t.reportFreq===t.targetFreq && fresh(t.received) && t.qualityFlags===0 &&
     t.repeat===false && Number.isInteger(t.rcpi) && t.rcpi>0 && t.rcpi<220 &&
     Number.isInteger(t.rsni) && t.rsni>0 && t.rsni<254) target="recent_report_unverified";
  // An ordered list of actual observations supplied by a fixture. No inference
  // that there were no intervening transitions, no attribution or dwell credit.
  let pattern="no_roundtrip_observed";
  let last=-1, prior=[];
  for(const h of history){
    if(!h || h.session!==session || !n(h.time) || h.time<=last ||
       h.time>now || !band(h.freq) || h.observed!==true) return {current,target,pattern:"unknown",reason:"history_invalid",action:false};
    last=h.time;
    if(now-h.time>60000) continue;
    const b=band(h.freq);
    if(prior.at(-1)!==b) prior.push(b);
  }
  if(prior.length>=3) pattern="band_roundtrip_observed";
  if(!prior.length) pattern="unknown";
  return {current,target,pattern,reason:"descriptive_only",action:false};
}
function cases() {
 const row={session:1,context:5,epoch:0,freq:2462,connected:true,present:true,collected:99000,source:"nl80211_signal_avg",dbm:-55};
 const target={session:1,receiverContext:5,epoch:0,source:"beacon_report",receiverFreq:2462,targetFreq:5745,targetContext:6,currentTargetContext:6,reportFreq:5745,received:99000,qualityFlags:0,repeat:false,rcpi:100,rsni:30};
 const input={now:100000,session:1,roster:"match",complete:true,rows:[row],history:[{session:1,time:98000,freq:2462,observed:true}],target:null};
 const check=(name,i,expect)=>{const got=diagnose(i);for(const [k,v] of Object.entries(expect))if(got[k]!==v)throw Error(name+" "+k+" "+JSON.stringify(got));if(got.action!==false)throw Error("action");return name};
 return [
 check("current only, no fabricated target",{...input},{current:"recent_collection_rf_age_unknown",target:"unknown"}),
 check("strict local diagnostic cutoff",{...input,rows:[{...row,collected:95000}]},{current:"unknown"}),
 check("future collection",{...input,rows:[{...row,collected:100001}]},{current:"unknown"}),
 check("retained legacy RSSI not collected",{...input,rows:[{...row,present:false}]},{current:"unknown"}),
 check("zero legacy epoch not invented",{...input,target},{target:"recent_report_unverified"}),
 check("link report not cross-band",{...input,target:{...target,source:"link_report"}},{target:"unknown"}),
 check("ambiguous RSNI",{...input,target:{...target,rsni:0}},{target:"unknown"}),
 check("target context changed",{...input,target:{...target,currentTargetContext:7}},{target:"unknown"}),
 check("possible repeat",{...input,target:{...target,repeat:true}},{target:"unknown"}),
 check("quality limitation",{...input,target:{...target,qualityFlags:1}},{target:"unknown"}),
 check("observed roundtrip",{...input,history:[{session:1,time:80000,freq:2462,observed:true},{session:1,time:90000,freq:5745,observed:true},{session:1,time:98000,freq:2462,observed:true}]},{pattern:"band_roundtrip_observed"}),
 check("same band observations not roundtrip",{...input,history:[{session:1,time:80000,freq:2462,observed:true},{session:1,time:90000,freq:2412,observed:true},{session:1,time:98000,freq:2462,observed:true}]},{pattern:"no_roundtrip_observed"}),
 check("history out of order",{...input,history:[{session:1,time:99000,freq:2462,observed:true},{session:1,time:98000,freq:5745,observed:true}]},{pattern:"unknown"}),
 check("unknown scope",{...input,roster:"unknown"},{current:"unknown",target:"unknown"}),
 check("partial view",{...input,complete:false},{current:"unknown",target:"unknown"}),
 check("duplicate association",{...input,rows:[row,row]},{current:"unknown",target:"unknown"}),
 check("prior session target",{...input,target:{...target,session:2}},{target:"unknown"}),
 check("no history",{...input,history:[]},{pattern:"unknown"}),
 check("oversize history",{...input,history:Array(17).fill(input.history[0])},{reason:"invalid"})
 ];
}
for (const name of cases()) console.log('PASS '+name);
