#!/usr/bin/env python3
"""Directed legacy beacon measurement differential, synthetic identities only.
Actual daemon object files + isolated test node handler, real private ubus.
No nl80211, RF, live authority, or Observer-generated measurement.
"""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import time

work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
env=dict(os.environ,UBSAN_OPTIONS="halt_on_error=1")
names=["hostapd.synthetic-a","hostapd.synthetic-b"]
macs=["02:00:00:00:00:01","02:00:00:00:00:02"]
bssids=["02:00:00:00:01:01","02:00:00:00:01:02"]
config=dict(local_mode=True,syslog=False,aggressiveness=0,probe_steering=False,
    assoc_steering=False,band_steering_interval=0,roam_scan_snr=0,
    roam_trigger_snr=0,link_measurement_interval=0,target_measurement_enabled=False,
    min_snr=0,load_kick_enabled=False,suppress_btm_query_replies=True,
    interfaces=[],local_sta_update=30000)

def stop(p):
    if p is None or p.poll() is not None: return
    p.terminate()
    try: p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill();p.wait(timeout=3);raise

def run(label,exe,mode):
    root=work/("trace-beacon-"+label);root.mkdir()
    acl=root/"acl";acl.mkdir()
    sock=root/"ubus.sock"
    broker=server=daemon=None
    deadline=time.monotonic()+15
    def wait(check):
        while time.monotonic()<deadline:
            for p in (broker,server,daemon):
                if p is not None: assert p.poll() is None,(label,p.args,p.returncode)
            value=check()
            if value: return value
            time.sleep(.02)
        raise AssertionError((label,"beacon phase deadline"))
    def read(log): return (root/log).read_text()
    def start(args,log,childenv=env):
        with (root/log).open("w") as f:
            return subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT,env=childenv)
    def cli(obj,method,args=None,ok=True):
        cmd=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
        if args is not None: cmd.append(json.dumps(args))
        p=subprocess.run(cmd,capture_output=True,text=True,env=env,timeout=3)
        assert (p.returncode==0)==ok,(label,method,p.returncode,p.stdout,p.stderr)
        if not ok:
            return p.returncode
        return json.loads(p.stdout) if p.stdout.strip() else None
    def query(method): return cli("usteer",method)
    def ctrl(method): cli("trace.control",method)
    def measure(mac,target,ok=True):
        return cli("usteer","measure_target",{"address":mac,"target_bssid":target},ok)
    def ledger():
        t=query("get_telemetry")["request_history"]
        assert t["capacity"]==128 and t["overwritten"]==0,t
        return t["requests"]
    def report(status):
        t=query("get_telemetry")
        rows=t["downlink"]
        if not rows or rows[0]["correlation_status"]!=status: return None
        assert len(rows)==1,rows
        row=rows[0]
        assert row["mac"]==macs[0] and row["source"]=="beacon_report",row
        assert row["receiver_bssid"]==bssids[0] and row["target_bssid"]==bssids[1],row
        assert row["target_node"]==names[1],row
        assert row["rcpi_raw"]==100 and row["rsni_raw"]==40,row
        assert row["correlation_verified"] is False and row["correlation"]=="unverified",row
        assert row["request_mode"]=="unknown",row
        return row
    def normalize(row):
        return {k:v for k,v in row.items() if k in (
            "mac","source","receiver_bssid","target_bssid","target_node","rcpi_raw","rsni_raw",
            "correlation_status","correlation_verified","correlation_candidates","compatible_request_id",
            "compatible_requested_mode","report_primary_freq_mhz","report_frequency_status",
            "request_mode","possible_repeat","possible_repeat_count","report_metadata","metadata_status")}
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log",
                     dict(env,OBSERVER_BEACON_FIXTURE="1"))
        wait(lambda:read("ap.log").startswith("READY "))
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"),
                     OBSERVER_TRACE_SOCKET=str(sock),OBSERVER_BEACON_FIXTURE="1"))
        wait(lambda:all("HELD "+p+"\n" in read("ap.log") for p in ("A","B")))
        ctrl("release_a")
        wait(lambda:query("local_info")[names[0]].get("rrm_nr"))
        ctrl("release_b")
        wait(lambda:query("local_info")[names[1]].get("rrm_nr"))
        local=query("local_info")
        assert [local[n]["bssid"] for n in names]==bssids,local
        assert not ledger()
        errors=[measure(macs[0],bssids[1],False)]
        cli("usteer","update_config",{"target_measurement_enabled":True})
        errors.append(measure(macs[0],"02:00:00:00:01:99",False))
        errors.append(measure(macs[1],bssids[0],False)) # no beacon capability
        assert not ledger()
        start_ms=time.monotonic_ns()//1000000
        result=measure(macs[0],bssids[1])
        assert result=={"request_id":1,"status":"rpc_accepted_not_delivery"},result
        req=ledger()
        assert len(req)==1,req
        assert start_ms<=req[0]["sent_ms"]<=time.monotonic_ns()//1000000,req
        assert req[0]["receiver_bssid"]==bssids[0] and req[0]["requested_bssid"]==bssids[1],req
        assert req[0]["source"]=="beacon_request" and req[0]["rpc_complete"] and req[0]["rpc_status"]==0,req
        assert req[0]["requested_mode"]==1 and req[0]["requested_duration_tu"]==30,req
        assert req[0]["requested_op_class"]==115 and req[0]["requested_channel"]==36,req
        assert req[0]["compatible_reports"]==0 and req[0]["observation_status"]=="awaiting_compatible_report",req
        errors.append(measure(macs[0],bssids[1],False)) # rate limit
        assert ledger()==req
        ctrl("beacon_good")
        good=wait(lambda:report("compatible"))
        assert good["compatible_request_id"]==1 and good["correlation_candidates"]==1,good
        assert good["report_primary_freq_mhz"]==5180 and not good["possible_repeat"],good
        assert ledger()[0]["compatible_reports"]==1
        ctrl("beacon_repeat")
        repeat=wait(lambda:(row if (row:=report("compatible")) and row["possible_repeat"] else None))
        assert repeat["possible_repeat_count"]==1 and repeat["received_ms"]==good["received_ms"],repeat
        assert ledger()[0]["compatible_reports"]==1
        ctrl("beacon_missing")
        missing=wait(lambda:report("insufficient_metadata"))
        assert "compatible_request_id" not in missing and not missing["possible_repeat"],missing
        ctrl("beacon_mismatch")
        mismatch=wait(lambda:report("scope_mismatch"))
        assert "compatible_request_id" not in mismatch and mismatch["report_primary_freq_mhz"]==5200,mismatch
        final=ledger()
        assert len(final)==1 and final[0]["compatible_reports"]==1 and final[0]["flagged_reports"]==0,final
        assert final[0]["observation_status"]=="compatible_report_observed",final
        cli("usteer","update_config",{"target_measurement_enabled":False})
        errors.append(measure(macs[0],bssids[1],False))
        assert ledger()==final
        stop(daemon);assert daemon.returncode==0,read("daemon.log")
        log=read("daemon.log")
        assert "runtime error:" not in log and "TRACE IP-SEND" not in log,log
        assert log.count("BEACON FIXTURE identity ")==2,log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped")),log
        lines=read("ap.log").splitlines()
        calls=[x.split(" ",3)[1:] for x in lines if x.startswith("CALL ")]
        raw=[x.split(" ",3)[1:] for x in lines if x.startswith("BLOB ")]
        active=[(a,m,json.loads(v)) for a,m,v in calls if m in ("rrm_beacon_req","link_measurement_req","del_client","bss_transition_request")]
        assert active==[("A","rrm_beacon_req",{"addr":macs[0],"bssid":bssids[1],"ssid":"synthetic",
                       "mode":1,"op_class":115,"channel":36,"duration":30})],active
        wire=[x for x in raw if x[1]=="rrm_beacon_req"]
        assert len(wire)==1 and wire[0][2],wire
        state={"errors":errors,"rpc":active,"wire":wire,"reports":[normalize(x) for x in (good,repeat,missing,mismatch)],
               "ledger":{k:v for k,v in final[0].items() if k!="sent_ms"}}
        print("BEACON EVIDENCE",label,json.dumps(state,sort_keys=True),flush=True)
        return state
    finally:
        failures=[]
        for p in (daemon,server,broker):
            try: stop(p)
            except Exception as exc: failures.append(exc)
        if sys.exc_info()[0] is not None or failures:
            for name in ("broker.log","ap.log","daemon.log"):
                if (root/name).is_file(): print("FAILURE LOG",label,name,read(name),flush=True)
        if any(p is not None and p.poll() is None for p in (daemon,server,broker)):
            raise RuntimeError("private beacon child still running")
        shutil.rmtree(root)
        if failures: raise RuntimeError("private beacon cleanup failed") from failures[0]

baseline=run("r24",work/"beacon-r24","legacy")
for label,exe,mode in (("default",work/"beacon-default","legacy"),
                       ("off",work/"beacon-lab","off"),("on",work/"beacon-lab","on"),
                       ("scoped",work/"beacon-lab","scoped")):
    assert run(label,exe,mode)==baseline,label
print("PASS differential synthetic identity directed legacy beacon request, immutable repeat, compatible/unverified and negative correlation across five variants",flush=True)
