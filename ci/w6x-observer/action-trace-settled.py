#!/usr/bin/env python3
"""Recurring context-stable actual-main reentry, no live authority."""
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
    suppress_btm_query_replies=False,interfaces=[],local_sta_update=2000)
def stop(p):
    if p is None or p.poll() is not None: return
    p.terminate()
    try: p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill();p.wait(timeout=3);raise

def run(label,exe,mode,outcome):
    root=work/("trace-settled-"+label+"-"+outcome);root.mkdir()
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
        server=start([str(work/"observer-trace-settled-ap"),str(sock)],"ap.log",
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
        def held(n):
            wait(lambda:all("HELD "+p+" "+str(n)+"\n" in read("ap.log") for p in ("A","B")))
        def complete(n,peer):
            # count actual completion of the entire daemon state machine;
            # a queued reply or AP receipt alone is not proof of completion.
            apid=ids[0 if peer=="A" else 1]
            wait(lambda:read("daemon.log").count("TRACE async "+apid+" rrm_nr_get_own\n")>=n)
            # synchronous read is a barrier after the asynchronous RRM send,
            # but not its DATA/STATUS; the next stage's timer is separate.
            wait(lambda:read("ap.log").count("CALL "+peer+" rrm_nr_get_own {}\n")>=n)
            query("local_info")
        for n in (1,2):
            held(n)
            ctrl("release_a");complete(n,"A")
            ctrl("release_b");complete(n,"B")
        initial=query("local_info")
        assert [initial[n]["n_assoc"] for n in names]==[1,1],initial
        assert [initial[n]["freq"] for n in names]==[2462,5180],initial
        held(3)
        ctrl("release_a");complete(3,"A")
        ctrl("query_reentry")
        wait(lambda:query("get_diagnostics")["counters"]["query_replies"]==1)
        complete(3,"B")
        assert [query("local_info")[n]["n_assoc"] for n in names]==[1,1]
        held(4)
        ctrl("release_a");complete(4,"A")
        ctrl("release_b");complete(4,"B")
        ctrl("query_reentry_fresh")
        wait(lambda:query("get_diagnostics")["counters"]["query_replies"]==2)
        count=2
        t=query("get_telemetry")
        assert t["schema_version"]==1 and not t["request_history"]["requests"],t
        assert not t["downlink"],t
        up=sorted([(x["mac"],x["node"],x["association_epoch"],x["freq_mhz"])
                   for x in t["uplink"]])
        assert [(x[0],x[1]) for x in up]==list(zip(macs,names)),up
        d=query("get_diagnostics")["counters"]
        assert d["rpc_ok"]==2 and d["query_replies"]==2,d
        assert query("get_config")["suppress_btm_query_replies"] is False
        stop(daemon);assert daemon.returncode==0,read("daemon.log")
        log=read("daemon.log")
        assert "runtime error:" not in log and "TRACE IP-SEND" not in log,log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped")),log
        def data(i,depth=0,ret=0):
            return ([] if ret else ["TRACE REENTRY DATA "+ids[i]+" depth="+str(depth)])+[
                "TRACE REENTRY STATUS "+ids[i]+" depth="+str(depth)+" ret="+str(ret)]
        expect=(data(0)+data(1))*2+data(0)+["TRACE REENTRY BTM enter depth=0"]+data(1,1,0 if outcome=="ok" else 9)+[
            "TRACE REENTRY BTM leave depth=0 ret=0"]+data(0)+data(1)+[
            "TRACE REENTRY BTM enter depth=0","TRACE REENTRY BTM leave depth=0 ret=0"]
        trace=[x for x in log.splitlines() if x.startswith("TRACE REENTRY ")]
        assert trace==expect,(label,outcome,trace,expect)
        identities=[x for x in log.splitlines() if x.startswith("STABLE IDENTITY ")]
        assert identities==["STABLE IDENTITY token="+str(token)+" A=stable B=stable queue=1" for token in (9,10)],identities
        owners=[x for x in log.splitlines() if x.startswith("STABLE OWNER ")]
        expected_owner=["STABLE OWNER WAIT_AUTHORITY token=9 private="+("preserved gap=unchanged" if outcome=="ok" else "revoked gap=advanced"),
                        "STABLE OWNER WAIT_AUTHORITY token=10 private="+("preserved" if outcome=="ok" else "new")+" gap=unchanged"]
        assert owners==(expected_owner if mode in ("on","scoped") else []),owners
        lines=read("ap.log").splitlines()
        release="REENTRY THIRD B before BTM reply"
        assert lines.count(release)==1,lines
        releases=[x for x in lines if x.startswith("RELEASE ")]
        assert releases==["RELEASE "+p+" "+str(n)+" "+(outcome if n==3 and p=="B" else "ok")
                         for n in (1,2,3,4) for p in ("A","B")],releases
        calls=[];raw=[]
        for line in lines:
            if line.startswith(("CALL ","BLOB ")):
                kind,peer,method,payload=line.split(" ",3)
                (calls if kind=="CALL" else raw).append((peer,method,
                    json.loads(payload) if kind=="CALL" else bytes.fromhex(payload).hex()))
        methods=["get_clients","get_status","rrm_nr_set","rrm_nr_get_own"]
        peers={}
        for peer in ("A","B"):
            peers[peer]={"calls":[x for x in calls if x[0]==peer],"raw":[x for x in raw if x[0]==peer]}
            for kind in ("calls","raw"):
                expected=["notify_response","bss_mgmt_enable"]+methods*3
                if peer=="A": expected+=["bss_transition_request"]
                expected+=methods
                if peer=="A": expected+=["bss_transition_request"]
                assert [x[1] for x in peers[peer][kind]]==expected,(label,outcome,peer,kind,peers)
        assert [x[2]["dialog_token"] for x in calls if x[1]=="bss_transition_request"]==[9,10],calls
        state={"peers":peers,"identities":identities,"uplink":up,
               "association_counts":[1,1],"counters":d,"ledger":t["request_history"]["requests"]}
        print("SETTLED REENTRY EVIDENCE",label,outcome,json.dumps(
            {"state":state,"trace":trace,"owner":owners,"release":release,"releases":releases},sort_keys=True),flush=True)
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
    baseline=run("r24",work/"settled-r24","legacy",outcome)
    for label,exe,mode in (("default",work/"settled-default","legacy"),
                           ("off",work/"settled-lab","off"),
                           ("on",work/"settled-lab","on"),
                           ("scoped",work/"settled-lab","scoped")):
        actual=run(label,exe,mode,outcome)
        assert actual==baseline,(label,outcome,baseline,actual)
    print("PASS settled daemon reentry "+outcome+": five variants, exact per-peer calls/payloads, depth and stable legacy state",flush=True)
print("PASS settled daemon reentry laboratory: no live authority, internal identity checks, queue and empty ledger",flush=True)
