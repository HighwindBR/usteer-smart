#!/usr/bin/env python3
"""Two-AP actual-main differential, with held collection and explicit phases.
Cross-AP startup ordering is recorded but not asserted: independent ubus
object enumeration and timers need not share a total order. Compare per-AP
startup, then the deliberately ordered actions after both held requests.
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
config=dict(local_mode=True,syslog=False,aggressiveness=0,
    probe_steering=False,assoc_steering=False,band_steering_interval=0,
    roam_scan_snr=0,roam_trigger_snr=0,link_measurement_interval=0,
    target_measurement_enabled=False,min_snr=0,load_kick_enabled=False,
    suppress_btm_query_replies=True,interfaces=[],local_sta_update=30000)
def stop(p):
    if p is None or p.poll() is not None: return
    p.terminate()
    try: p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill();p.wait(timeout=3);raise

def run(label,exe,mode):
    root=work/("trace-pair-"+label);root.mkdir()
    acl=root/"acl";acl.mkdir()
    sock=root/"ubus.sock"
    broker=server=daemon=None
    deadline=time.monotonic()+20
    def wait(check):
        while time.monotonic()<deadline:
            for p in (broker,server,daemon):
                if p is not None: assert p.poll() is None,(label,p.args,p.returncode)
            value=check()
            if value: return value  # empty list is not a delivered report
            time.sleep(.02)
        raise AssertionError((label,"phase deadline"))
    def start(args,log,childenv=env):
        with (root/log).open("w") as f:
            return subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT,env=childenv)
    def read(log): return (root/log).read_text()
    def cli(obj,method,args=None,ok=True):
        argv=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
        if args is not None: argv.append(json.dumps(args))
        p=subprocess.run(argv,capture_output=True,text=True,env=env,timeout=3)
        assert (p.returncode==0)==ok,(label,argv,p.returncode,p.stderr)
        return json.loads(p.stdout) if p.stdout.strip() else None
    def query(method): return cli("usteer",method)
    def ctrl(method): cli("trace.control",method)
    def diag():
        d=query("get_diagnostics")
        return {"counters":d["counters"],
                "history":[{k:v for k,v in x.items() if k!="monotonic_ms"} for x in d["history"]],
                "clients":[{k:v for k,v in x.items() if k not in
                    ("remaining_ms","last_band_ms","last_roam_ms")} for x in d["clients"]]}
    def telemetry():
        t=query("get_telemetry")
        assert t["schema_version"]==1
        assert not t["request_history"]["requests"],t
        return {"up":[{k:x[k] for k in ("mac","node","freq_mhz","signal_valid","collection_source")
                        }|({"signal_dbm":x["signal_dbm"]} if "signal_dbm" in x else {}) for x in t["uplink"]],
                "down":[{k:x[k] for k in ("mac","source","target_node","rcpi_raw","rsni_raw",
                        "correlation_status","correlation_verified","possible_repeat")} for x in t["downlink"]],
                "requests":t["request_history"]["requests"]}
    def client_info(): return cli("usteer","get_client_info",{"address":macs[0]})
    def probes(): return client_info()["nodes"][names[0]]["stats"]["probe"]["requests"]
    def signal():
        clients=query("get_clients")
        return int(clients[macs[0]][names[0]]["signal"])&0xffffffff
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log")
        ready=wait(lambda:read("ap.log") if read("ap.log").startswith("READY ") else None)
        ids=dict(zip(ready.splitlines()[0].split()[1:],("A","B")))
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"),
                     OBSERVER_TRACE_SOCKET=str(sock)))
        wait(lambda:all("HELD "+n+"\n" in read("ap.log") for n in ("A","B")))
        # Every test uses the same application input order after both
        # APs have requested clients. No synthetic change to daemon internals.
        ctrl("release_a")
        wait(lambda:query("local_info")[names[0]].get("rrm_nr"))
        ctrl("release_b")
        wait(lambda:query("local_info")[names[1]].get("rrm_nr"))
        before=query("get_config")
        cli("usteer","update_config",{"aggressiveness":99},ok=False)
        assert query("get_config")==before
        initial=query("local_info")
        assert [initial[n]["n_assoc"] for n in names]==[1,1],initial
        assert [initial[n]["freq"] for n in names]==[2462,5180],initial
        ctrl("query_suppressed")
        ctrl("probe_one")
        wait(lambda:probes()==1)
        assert signal()==(-62&0xffffffff)
        ctrl("link_report")
        wait(lambda:telemetry()["down"])
        t=telemetry()
        assert len(t["up"])==2 and len(t["down"])==1,t
        assert t["down"][0]["rcpi_raw"]==100 and t["down"][0]["rsni_raw"]==40,t
        assert diag()["counters"]["query_replies"]==0
        cli("usteer","update_config",{"suppress_btm_query_replies":False})
        changed=query("get_config")
        assert changed["suppress_btm_query_replies"]==False
        ctrl("query_allowed")
        wait(lambda:read("ap.log").count("BTM STATUS ")==7)
        wait(lambda:diag()["counters"]["query_replies"]==2)
        assert query("get_config")==changed
        # Old token10 was queued before suppression; token11 arrived while
        # suppressed; token12 was queued twice after opt-out. Exactly one
        # new reply may survive. A later fresh token10 must work again.
        ctrl("query_fresh")
        wait(lambda:diag()["counters"]["query_replies"]==3)
        assert query("get_config")==changed
        ctrl("probe_two")
        wait(lambda:probes()==2)
        # Legacy connected-station policy ignores later probe RSSI once a
        # signal exists. Use actual request counter as delivery barrier.
        assert signal()==(-62&0xffffffff)
        state={"config_initial":before,"config_changed":changed,"nodes":initial,
               "clients":query("get_clients"),"client_info":client_info(),"telemetry":telemetry(),"diag":diag()}
        assert state["diag"]["counters"]["rpc_ok"]==3,state
        assert state["diag"]["counters"]["query_replies"]==3,state
        # Actual legacy deny/accept through private hostapd-shaped ubus.
        # The dedicated station is not associated and has no alternative AP.
        # Capture subscriber STATUS, not just aggregate delivery or counters.
        policy_before=query("get_config")
        cli("usteer","update_config",{"probe_steering":True,"min_connect_snr":-70,
                                     "initial_connect_delay":0})
        state["policy_enabled"]=query("get_config")
        assert state["policy_enabled"]["probe_steering"] is True
        assert state["policy_enabled"]["min_connect_snr"] & 0xffffffff == -70 & 0xffffffff
        def policy_station():
            return cli("usteer","get_client_info",{"address":"02:00:00:00:00:03"})["nodes"][names[0]]
        ctrl("deny_probe")
        denied=policy_station()
        assert denied["stats"]["probe"]=={"requests":1,"blocked_cur":1,"blocked_total":1},denied
        assert denied["signal"] & 0xffffffff == -90 & 0xffffffff,denied
        ctrl("accept_auth")
        auth=policy_station()
        assert auth["stats"]["auth"]=={"requests":1,"blocked_cur":0,"blocked_total":0},auth
        assert auth["stats"]["probe"]==denied["stats"]["probe"],auth
        ctrl("accept_probe")
        accepted=policy_station()
        assert accepted["stats"]["probe"]=={"requests":2,"blocked_cur":0,"blocked_total":1},accepted
        assert accepted["signal"] & 0xffffffff == -55 & 0xffffffff,accepted
        assert "02:00:00:00:00:03" not in query("connected_clients")[names[0]]
        state["policy_stations"]=[denied,auth,accepted]
        state["policy_ledger"]=telemetry()["requests"]
        cli("usteer","update_config",{k:policy_before[k] for k in
            ("probe_steering","min_connect_snr","initial_connect_delay")})
        assert query("get_config")==policy_before
        # Real legacy configuration mutation, only to private synthetic APs.
        cli("usteer","update_config",{"ssid_list":["excluded"]})
        state["config_disabled"]=query("get_config")
        state["clients_disabled"]=query("get_clients")
        state["diag_disabled"]=diag()
        assert time.monotonic()<deadline
        stop(daemon);assert daemon.returncode==0,read("daemon.log")
        dlog=read("daemon.log")
        assert "runtime error:" not in dlog and "TRACE IP-SEND" not in dlog,dlog
        assert ("observer-lab: coordinator unavailable (no independent authority)" in dlog)==(mode in ("on","scoped")),dlog
        lines=read("ap.log").splitlines()
        raw=[];calls=[];ordered=[];statuses=[];btm_statuses=[];phase=False
        for line in lines:
            if line=="MARK release_a": phase=True
            if line.startswith(("CALL ","BLOB ")):
                kind,peer,method,payload=line.split(" ",3)
                value=json.loads(payload) if kind=="CALL" else bytes.fromhex(payload).hex()
                (calls if kind=="CALL" else raw).append((peer,method,value))
                if phase: ordered.append((kind,peer,method,value))
            elif phase and line.startswith("MARK "): ordered.append(("MARK",line[5:]))
            elif line.startswith("BTM STATUS "):
                _,_,slot,ret=line.split()
                btm_statuses.append((slot,int(ret)))
            elif line=="BTM BURST sent before token9 reply":
                ordered.append(("BTM BURST",))
            elif line.startswith("NOTIFY_STATUS "):
                _,method,ret=line.split()
                statuses.append((method,int(ret)))
                if phase: ordered.append(("NOTIFY_STATUS",method,int(ret)))
        assert statuses==[("deny_probe",17),("accept_auth",0),("accept_probe",0)],statuses
        assert sorted(btm_statuses)==[("config0",0),("config1",0),("query0",1),
            ("query1",1),("query2",0),("query3",1),("query4",1)],btm_statuses
        assert lines.count("BTM BURST sent before token9 reply")==1,lines
        by_peer={p:{"calls":[x for x in calls if x[0]==p],
                    "raw":[x for x in raw if x[0]==p]} for p in ("A","B")}
        methods=["notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"]
        for peer in ("A","B"):
            expected=methods+(["bss_transition_request"]*3 if peer=="A" else [])
            for kind in ("calls","raw"):
                assert [x[1] for x in by_peer[peer][kind]]==expected,(label,peer,kind,by_peer)
        brrm=[x[2] for x in calls if x[:2]==("B","rrm_nr_set")]
        assert len(brrm)==1 and len(brrm[0]["list"])==1,brrm
        btm=[x[2] for x in calls if x[1]=="bss_transition_request"]
        assert [x["dialog_token"] for x in btm]==[9,12,10],btm
        trace=[];peer_api={"A":[],"B":[]};other=[]
        for line in dlog.splitlines():
            if not line.startswith("TRACE "): continue
            words=line.split()
            if len(words)>=3 and words[1] in ("subscribe","unsubscribe","invoke","async") and words[2] in ids:
                words[2]=ids[words[2]];normalized=" ".join(words)
                peer_api[words[2]].append(normalized);trace.append(normalized)
            else: other.append(line);trace.append(line)
        for p in ("A","B"):
            assert peer_api[p].count("TRACE subscribe "+p)==1,trace
            assert peer_api[p].count("TRACE unsubscribe "+p)==1,trace
        assert other.count("TRACE lookup hostapd.*")==1,trace
        assert other.count("TRACE event-handler ubus.object.add")==1,trace
        assert other.count("TRACE register-subscriber")==2,trace
        print("PAIR EVIDENCE",label,json.dumps({"calls":calls,"raw":raw,"api":trace,"state":state,"statuses":statuses,"btm_statuses":sorted(btm_statuses)},sort_keys=True),flush=True)
        return {"by_peer":by_peer,"ordered":ordered,"peer_api":peer_api,"other":other,"state":state,"btm_statuses":sorted(btm_statuses)}
    finally:
        failures=[]
        for p in (daemon,server,broker):
            try: stop(p)
            except Exception as exc: failures.append(exc)
        if sys.exc_info()[0] is not None or failures:
            for name in ("broker.log","ap.log","daemon.log"):
                if (root/name).is_file(): print("FAILURE LOG",label,name,read(name),flush=True)
        if any(p is not None and p.poll() is None for p in (daemon,server,broker)):
            raise RuntimeError("private pair child still running; refusing cleanup")
        shutil.rmtree(root)
        if failures: raise RuntimeError("private pair cleanup failed") from failures[0]

baseline=run("r24",work/"r24-build/usteerd","legacy")
for label,exe,mode in (("default",work/"build/usteerd","legacy"),
                       ("off",work/"build/usteerd-observer-lab","off"),
                       ("on",work/"build/usteerd-observer-lab","on"),
                       ("scoped",work/"build/usteerd-observer-lab","scoped")):
    actual=run(label,exe,mode)
    assert actual==baseline,(label,baseline,actual)
print("PASS differential two controlled APs: exact per-peer typed payloads, ordered release/report/BTM actions, config rejection/commit, legacy state and unsubscribe",flush=True)
print("PASS differential actual legacy probe deny17, auth accept0, probe accept0, per-subscriber status and blocked counters across five variants",flush=True)

print("PASS differential actual private ubus BTM queued generation cancellation, duplicate coalescing, suppressed arrival and fresh token recovery across five variants",flush=True)
