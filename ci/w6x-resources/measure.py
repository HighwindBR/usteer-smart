#!/usr/bin/env python3
"""Bounded actual-main native workload. No live authority or RF.
Latency includes ubus CLI process creation, broker, fixture, subscriber
completion status and return; CPU and memory sampled from daemon only. No performance PASS
threshold until a baseline is measured. Stack .su is separate evidence.
"""
import json
import math
import os
import pathlib
import random
import shutil
import subprocess
import sys
import time

work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
assert os.readlink("/proc/self/ns/net")!=os.environ["OBSERVER_HOST_NETNS"]
assert {row["ifname"] for row in json.loads(subprocess.check_output(["ip","-j","link","show"],text=True))}=={"lo"}
assert not subprocess.check_output(["ip","route","show","default"],text=True).strip()
assert not subprocess.check_output(["ip","-6","route","show","default"],text=True).strip()
names=["hostapd.synthetic-a","hostapd.synthetic-b"]
mac="02:00:00:00:00:01"
config=dict(local_mode=True,syslog=False,aggressiveness=0,probe_steering=False,
    assoc_steering=False,band_steering_interval=0,roam_scan_snr=0,roam_trigger_snr=0,
    link_measurement_interval=0,target_measurement_enabled=False,min_snr=0,
    load_kick_enabled=False,suppress_btm_query_replies=True,interfaces=[],local_sta_update=30000)
hz=os.sysconf("SC_CLK_TCK")

def sample(pid):
    root=pathlib.Path("/proc")/str(pid)
    stat=(root/"stat").read_text().rsplit(")",1)[1].split()
    # After comm, index 0 is field 3 (state); fields 14,15 are CPU.
    sched=(root/"schedstat").read_text().split()
    assert len(sched)==3 and all(x.isdecimal() for x in sched),sched
    result={"cpu_ticks":int(stat[11])+int(stat[12]),"sched_runtime_ns":int(sched[0])}
    for file,keys in (("status",("VmRSS","VmHWM","VmSize")),
                      ("smaps_rollup",("Rss","Pss","Private_Dirty","Private_Clean"))):
        rows={}
        for line in (root/file).read_text().splitlines():
            key,sep,val=line.partition(":")
            if sep and key in keys:
                fields=val.split()
                assert fields[1]=="kB"
                rows[key]=int(fields[0])
        assert set(rows)==set(keys),rows
        result.update(rows)
    return result

def quantiles(ns):
    ns=sorted(ns)
    return {name:round(ns[math.ceil(q*len(ns))-1]/1e6,4)
            for name,q in (("p50_ms",.5),("p95_ms",.95),("p99_ms",.99),("max_ms",1))}

def stop(p):
    if p is not None and p.poll() is None:
        p.terminate()
        try: p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill();p.wait(timeout=3);raise

def run(label,exe,mode,rep):
    root=work/("resource-"+str(rep)+"-"+label);root.mkdir()
    acl=root/"acl";acl.mkdir()
    sock=root/"ubus.sock"
    broker=server=daemon=None
    deadline=time.monotonic()+20
    def alive():
        assert time.monotonic()<deadline,(label,"deadline before periodic poll")
        for p in (broker,server,daemon):
            if p is not None: assert p.poll() is None,(p.args,p.returncode)
    def start(args,log,env=None):
        with (root/log).open("w") as f:
            return subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT,env=env)
    def read(log): return (root/log).read_text()
    def wait(fn):
        while True:
            alive()
            v=fn()
            if v: return v
            time.sleep(.02)
    def cli(obj,method,args=None):
        alive()
        argv=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
        if args is not None: argv.append(json.dumps(args))
        p=subprocess.run(argv,check=True,capture_output=True,text=True,timeout=2)
        return json.loads(p.stdout) if p.stdout.strip() else None
    def ctrl(method): return cli("trace.control",method)
    def query(method,args=None): return cli("usteer",method,args)
    def count():
        return query("get_client_info",{"address":mac})["nodes"][names[0]]["stats"]["probe"]
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log",
                     dict(os.environ,OBSERVER_RESOURCE_FIXTURE="1"))
        wait(lambda:read("ap.log").startswith("READY "))
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(os.environ,LD_PRELOAD=str(work/"observer-trace-shim.so"),
                     OBSERVER_TRACE_SOCKET=str(sock)))
        wait(lambda:all("HELD "+n+"\n" in read("ap.log") for n in ("A","B")))
        for i,peer in enumerate(("a","b")):
            ctrl("release_"+peer)
            wait(lambda:query("local_info")[names[i]].get("rrm_nr"))
        assert [query("local_info")[n]["n_assoc"] for n in names]==[1,1]
        assert count()["requests"]==0
        for _ in range(32): ctrl("resource_probe")
        assert count()=={"requests":32,"blocked_cur":0,"blocked_total":0}
        time.sleep(.15)
        phases=[]
        expected=32
        for phase,n in (("steady",2048),("config_churn",1024)):
            before=sample(daemon.pid)
            begin=time.monotonic_ns()
            probe_ns=[];cfg_ns=[];checkpoints=[]
            for i in range(n):
                if phase=="config_churn" and i%8==0:
                    t=time.monotonic_ns()
                    query("update_config",{"suppress_btm_query_replies":bool((i//8)%2)})
                    cfg_ns.append(time.monotonic_ns()-t)
                t=time.monotonic_ns()
                ctrl("resource_probe")
                probe_ns.append(time.monotonic_ns()-t)
                if (i+1)%256==0:
                    checkpoints.append({"probes":i+1,"memory":sample(daemon.pid)})
            expected+=n
            # Explicit delivery barrier: every legacy probe accepted exactly once.
            assert count()=={"requests":expected,"blocked_cur":0,"blocked_total":0}
            elapsed=time.monotonic_ns()-begin
            after=sample(daemon.pid)
            runtime=after["sched_runtime_ns"]-before["sched_runtime_ns"]
            assert 0<runtime<=elapsed,(label,phase,runtime,elapsed)
            phases.append({"sched_runtime_ns":runtime,"sched_runtime_ns_per_operation":runtime/(n+len(cfg_ns)),
                "checkpoints":checkpoints,"phase":phase,"probes":n,"config_writes":len(cfg_ns),
                "elapsed_ms":round(elapsed/1e6,3),
                "daemon_cpu_ticks":after["cpu_ticks"]-before["cpu_ticks"],
                "daemon_cpu_ms":1000*(after["cpu_ticks"]-before["cpu_ticks"])/hz,
                "before":before,"after":after,"probe_roundtrip":quantiles(probe_ns),
                "config_roundtrip":quantiles(cfg_ns) if cfg_ns else None})
        assert query("get_config")["suppress_btm_query_replies"] is True
        assert not query("get_telemetry")["request_history"]["requests"]
        d=query("get_diagnostics")["counters"]
        assert all(d[k]==0 for k in ("rpc_ok","rpc_failed","query_replies","band_requests","roam_requests"))
        assert [query("local_info")[n]["n_assoc"] for n in names]==[1,1]
        alive()
        stop(daemon);assert daemon.returncode==0
        log=read("daemon.log")
        assert "TRACE IP-SEND" not in log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped"))
        calls=[line.split(" ",3)[1:3] for line in read("ap.log").splitlines() if line.startswith("CALL ")]
        for peer in ("A","B"):
            assert [m for p,m in calls if p==peer]==["notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"],calls
        print("RESOURCE EVIDENCE",json.dumps({"schema":2,"variant":label,"repeat":rep,"hz":hz,"phases":phases,
            "accepted":expected,"calls":sorted(calls)},sort_keys=True),flush=True)
    finally:
        failures=[]
        for p in (daemon,server,broker):
            try: stop(p)
            except Exception as exc: failures.append(exc)
        if sys.exc_info()[0] is not None or failures:
            for name in ("broker.log","ap.log","daemon.log"):
                if (root/name).exists(): print("FAILURE LOG",label,name,read(name),flush=True)
        if any(p is not None and p.poll() is None for p in (daemon,server,broker)):
            raise RuntimeError("private child still alive")
        shutil.rmtree(root)
        if failures: raise RuntimeError("cleanup failed") from failures[0]

variants=[("r24",work/"r24-build/usteerd","legacy"),
    ("default",work/"build/usteerd","legacy"),
    ("off",work/"build/usteerd-observer-lab","off"),
    ("on",work/"build/usteerd-observer-lab","on"),
    ("scoped",work/"build/usteerd-observer-lab","scoped")]
rng=random.Random(306)
for rep in range(3):
    order=variants[:];rng.shuffle(order)
    for label,exe,mode in order: run(label,exe,mode,rep)
print("PASS acknowledged native workload completed all 15 runs with nonzero scheduler runtime and exact legacy controls",flush=True)
print("NOTICE schedstat runtime is task scheduler execution time, not separate user/system; CPU/RSS/latency descriptive only; config churn not association churn; no ARM runtime claim",flush=True)
