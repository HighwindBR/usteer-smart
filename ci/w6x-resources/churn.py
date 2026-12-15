#!/usr/bin/env python3
"""Actual-main periodic census churn in private ubus, no RF or authority.
Thirty explicit transitions per variant, 2 APs, at most 32 associated clients.
Observe membership after both actual get_clients replies, not atomic RF roam.
"""
import json, os, pathlib, random, shutil, subprocess, sys, time
work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
assert os.readlink("/proc/self/ns/net")!=os.environ["OBSERVER_HOST_NETNS"]
assert {r["ifname"] for r in json.loads(subprocess.check_output(["ip","-j","link","show"],text=True))}=={"lo"}
for flags in ([],["-6"]):
    assert not subprocess.check_output(["ip",*flags,"route","show","default"],text=True).strip()
names=["hostapd.synthetic-a","hostapd.synthetic-b"]
config=dict(local_mode=True,syslog=False,aggressiveness=0,probe_steering=False,
    assoc_steering=False,band_steering_interval=0,roam_scan_snr=0,roam_trigger_snr=0,
    link_measurement_interval=0,target_measurement_enabled=False,min_snr=0,
    load_kick_enabled=False,suppress_btm_query_replies=True,interfaces=[],
    local_sta_update=500,local_sta_timeout=600)
def expected(epoch):
    phase=epoch%6
    def mac(i): return f"02:00:00:00:00:{i:02x}"
    return {n:sorted(mac(i) for i in
        ([] if phase in (2,4) else range(16+16*j,32+16*j) if phase==3
         else [1+(1-j if phase==1 else j)])) for j,n in enumerate(names)}
def memory(pid):
    root=pathlib.Path("/proc")/str(pid)
    data={"runtime_ns":int((root/"schedstat").read_text().split()[0])}
    for file,keys in (("status",("VmRSS","VmHWM","VmSize")),
                      ("smaps_rollup",("Rss","Pss","Private_Dirty","Private_Clean"))):
        for line in (root/file).read_text().splitlines():
            key,sep,value=line.partition(":")
            if sep and key in keys:
                fields=value.split();assert fields[1]=="kB"
                data[key]=int(fields[0])
        assert set(keys)<=data.keys()
    return data
def stop(p):
    if p is not None and p.poll() is None:
        p.terminate()
        try: p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill();p.wait(timeout=3);raise
def run(label,exe,mode):
    root=work/("churn-"+label);root.mkdir()
    acl=root/"acl";acl.mkdir()
    sock=root/"ubus.sock"
    broker=server=daemon=None
    deadline=time.monotonic()+70
    def alive():
        assert time.monotonic()<deadline,(label,"global deadline")
        for p in (broker,server,daemon):
            if p is not None: assert p.poll() is None,(label,p.args,p.returncode)
    def start(args,log,env=None):
        with (root/log).open("w") as f:
            return subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT,env=env)
    def read(log): return (root/log).read_text()
    def wait(check,seconds=5):
        until=time.monotonic()+seconds
        while time.monotonic()<until:
            alive()
            result=check()
            if result: return result
            time.sleep(.025)
        raise AssertionError((label,"phase timeout"))
    def cli(obj,method,args=None):
        alive()
        argv=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
        if args is not None: argv.append(json.dumps(args))
        p=subprocess.run(argv,check=True,capture_output=True,text=True,timeout=2)
        return json.loads(p.stdout) if p.stdout.strip() else None
    def query(method): return cli("usteer",method)
    def settled(epoch):
        want=expected(epoch)
        lines=read("ap.log").splitlines()
        if not all(f"CHURN {epoch} {peer} {len(want[n])}" in lines
                   for peer,n in zip(("A","B"),names)): return False
        nodes=query("local_info")
        if set(nodes)!=set(names) or not all(nodes[n].get("rrm_nr") for n in names): return False
        clients=query("connected_clients")
        if set(clients)!=set(names): return False
        return (all(sorted(clients[n])==want[n] and nodes[n]["n_assoc"]==len(want[n]) for n in names)
                and all(row["roam-state-machine"]["kick-count"]==0
                        for n in names for row in clients[n].values()))
    def drained():
        # Empty-census stages must also expire disconnected legacy entries.
        # Compare actual station table, not just the association membership.
        return query("get_clients")=={}
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log",
                     dict(os.environ,OBSERVER_CHURN_FIXTURE="1"))
        wait(lambda:read("ap.log").startswith("READY "))
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(os.environ,LD_PRELOAD=str(work/"observer-trace-shim.so"),
                     OBSERVER_TRACE_SOCKET=str(sock)))
        # Wait for usteer and initial census before querying any RPC.
        wait(lambda:all(f"CHURN 0 {p} 1" in read("ap.log") for p in ("A","B")))
        wait(lambda:set(query("local_info"))==set(names))
        wait(lambda:settled(0))
        initial=memory(daemon.pid);start_ns=time.monotonic_ns()
        records=[]
        for epoch in range(1,31):
            t=time.monotonic_ns()
            cli("trace.control","churn_next")
            wait(lambda:settled(epoch))
            convergence=time.monotonic_ns()-t
            if epoch%6 in (2,4): wait(drained,seconds=4)
            records.append({"epoch":epoch,"phase":epoch%6,
                "counts":[len(expected(epoch)[n]) for n in names],
                "drained":epoch%6 in (2,4),"convergence_ms":convergence/1e6,
                "memory":memory(daemon.pid)})
        final=memory(daemon.pid);elapsed=time.monotonic_ns()-start_ns
        assert 0<final["runtime_ns"]-initial["runtime_ns"]<=elapsed
        assert not query("get_telemetry")["request_history"]["requests"]
        d=query("get_diagnostics")["counters"]
        assert all(d[k]==0 for k in ("rpc_ok","rpc_failed","query_replies","band_requests","roam_requests")),d
        assert settled(30)
        stop(daemon);assert daemon.returncode==0
        log=read("daemon.log")
        assert "TRACE IP-SEND" not in log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped"))
        calls=[line.split(" ",3)[1:3] for line in read("ap.log").splitlines() if line.startswith("CALL ")]
        allowed={"notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"}
        assert all(p in ("A","B") and m in allowed for p,m in calls),calls
        assert all(sum(p==peer and m=="get_clients" for p,m in calls)>=31 for peer in ("A","B"))
        print("CHURN EVIDENCE",json.dumps({"variant":label,"initial":initial,"final":final,
            "elapsed_ms":elapsed/1e6,"records":records,"calls":len(calls)},sort_keys=True),flush=True)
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
    ("default",work/"build/usteerd","legacy"),("off",work/"build/usteerd-observer-lab","off"),
    ("on",work/"build/usteerd-observer-lab","on"),("scoped",work/"build/usteerd-observer-lab","scoped")]
random.Random(307).shuffle(variants)
for label,exe,mode in variants: run(label,exe,mode)
print("PASS periodic census churn: 150 transitions, exact settled memberships and expiry at every empty phase, no action RPCs",flush=True)
print("NOTICE short bounded churn, asynchronous synthetic AP census, not actual RF roaming or long soak",flush=True)
