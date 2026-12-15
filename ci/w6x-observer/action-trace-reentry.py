#!/usr/bin/env python3
"""Bounded actual-main relinked identity inspection. No live authority."""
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
    suppress_btm_query_replies=False,interfaces=[],local_sta_update=30000)
def stop(p):
    if p is None or p.poll() is not None: return
    p.terminate()
    try: p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill();p.wait(timeout=3);raise

def run(label,exe,mode,outcome):
    root=work/("trace-reentry-"+label+"-"+outcome);root.mkdir()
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
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log",
                     dict(env,OBSERVER_DAEMON_REENTRY=outcome))
        ready=wait(lambda:read("ap.log") if read("ap.log").startswith("READY ") else None)
        ids=ready.splitlines()[0].split()[1:]
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"),
            OBSERVER_TRACE_SOCKET=str(sock),OBSERVER_DAEMON_REENTRY=outcome))
        wait(lambda:all("HELD "+n+"\n" in read("ap.log") for n in ("A","B")))
        ctrl("release_a")
        wait(lambda:query("local_info")[names[0]].get("rrm_nr"))
        initial=query("local_info")
        assert [initial[n]["n_assoc"] for n in names]==[1,0],initial
        ctrl("query_reentry")
        wait(lambda:query("get_diagnostics")["counters"]["query_replies"]==1)
        wait(lambda:query("local_info")[names[1]].get("rrm_nr"))
        count=1 if outcome=="ok" else 0
        local=query("local_info")
        assert [local[n]["n_assoc"] for n in names]==[1,count],local
        ctrl("query_reentry_fresh")
        wait(lambda:query("get_diagnostics")["counters"]["query_replies"]==2)
        t=query("get_telemetry")
        assert t["schema_version"]==1 and not t["request_history"]["requests"],t
        assert not t["downlink"],t
        up=sorted([(x["mac"],x["node"],x["association_epoch"],x["freq_mhz"])
                   for x in t["uplink"]])
        assert [(x[0],x[1]) for x in up]==list(zip(macs[:1+count],names[:1+count])),up
        d=query("get_diagnostics")["counters"]
        assert d["rpc_ok"]==2 and d["query_replies"]==2,d
        assert query("get_config")["suppress_btm_query_replies"] is False
        stop(daemon);assert daemon.returncode==0,read("daemon.log")
        log=read("daemon.log")
        assert "runtime error:" not in log and "TRACE IP-SEND" not in log,log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped")),log
        expect=["TRACE REENTRY DATA "+ids[0]+" depth=0",
                "TRACE REENTRY STATUS "+ids[0]+" depth=0 ret=0",
                "TRACE REENTRY BTM enter depth=0"]
        if count: expect+=["TRACE REENTRY DATA "+ids[1]+" depth=1"]
        expect+=["TRACE REENTRY STATUS "+ids[1]+" depth=1 ret="+("0" if count else "9"),
                 "TRACE REENTRY BTM leave depth=0 ret=0",
                 "TRACE REENTRY BTM enter depth=0","TRACE REENTRY BTM leave depth=0 ret=0"]
        trace=[x for x in log.splitlines() if x.startswith("TRACE REENTRY ")]
        assert trace==expect,(label,outcome,trace,expect)
        identities=[x for x in log.splitlines() if x.startswith("REENTRY IDENTITY ")]
        assert identities==["REENTRY IDENTITY token="+str(token)+" A=stable B="+
            ("associated" if count else "absent")+" queue=1" for token in (9,10)],identities
        owners=[x for x in log.splitlines() if x.startswith("REENTRY OWNER ")]
        assert owners==(["REENTRY OWNER WAIT_AUTHORITY token=9","REENTRY OWNER WAIT_AUTHORITY token=10"]
            if mode in ("on","scoped") else []),owners
        lines=read("ap.log").splitlines()
        release="REENTRY RELEASE B "+outcome+" before BTM reply"
        assert lines.count(release)==1,lines
        calls=[];raw=[]
        for line in lines:
            if line.startswith(("CALL ","BLOB ")):
                kind,peer,method,payload=line.split(" ",3)
                (calls if kind=="CALL" else raw).append((peer,method,
                    json.loads(payload) if kind=="CALL" else bytes.fromhex(payload).hex()))
        methods=["notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"]
        peers={}
        for peer in ("A","B"):
            peers[peer]={"calls":[x for x in calls if x[0]==peer],"raw":[x for x in raw if x[0]==peer]}
            for kind in ("calls","raw"):
                assert [x[1] for x in peers[peer][kind]]==methods+(["bss_transition_request"]*2 if peer=="A" else []),peers
        assert [x[2]["dialog_token"] for x in calls if x[1]=="bss_transition_request"]==[9,10],calls
        state={"peers":peers,"identities":identities,"uplink":up,
               "association_counts":[1,count],"counters":d,"ledger":t["request_history"]["requests"]}
        print("REENTRY DAEMON EVIDENCE",label,outcome,json.dumps(
            {"state":state,"trace":trace,"owner":owners,"release":release},sort_keys=True),flush=True)
        return state
    finally:
        failures=[]
        for p in (daemon,server,broker):
            try: stop(p)
            except Exception as exc: failures.append(exc)
        if sys.exc_info()[0] is not None or failures:
            for name in ("broker.log","ap.log","daemon.log"):
                if (root/name).is_file(): print("FAILURE LOG",label,outcome,name,read(name),flush=True)
        if any(p is not None and p.poll() is None for p in (daemon,server,broker)):
            raise RuntimeError("private child still running; refusing cleanup")
        shutil.rmtree(root)
        if failures: raise RuntimeError("private cleanup failed") from failures[0]

assert os.readlink("/proc/self/ns/net")!=os.environ["OBSERVER_HOST_NETNS"]
assert len(subprocess.check_output(["ip","-o","link","show"],text=True).splitlines())==1
subprocess.run(["ip","link","set","lo","up"],check=True)
for family in ("-4","-6"):
    assert not subprocess.check_output(["ip",family,"route","show","default"],text=True).strip()
for outcome in ("ok","error"):
    baseline=run("r24",work/"reentry-r24","legacy",outcome)
    for label,exe,mode in (("default",work/"reentry-default","legacy"),
                           ("off",work/"reentry-lab","off"),
                           ("on",work/"reentry-lab","on"),
                           ("scoped",work/"reentry-lab","scoped")):
        actual=run(label,exe,mode,outcome)
        assert actual==baseline,(label,outcome,baseline,actual)
    print("PASS integrated daemon reentry "+outcome+": five variants, exact per-peer calls/payloads, depth and stable legacy state",flush=True)
print("PASS integrated daemon reentry laboratory: no live authority, internal identity checks, queue and empty ledger",flush=True)
