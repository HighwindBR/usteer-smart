#!/usr/bin/env python3
"""Private broker, real frozen r24 daemon, synthetic AP census only.
No new production queries, no RF, no authority. Fixed one outstanding CLI call.
"""
import json, os, pathlib, shutil, subprocess, sys, time
work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
assert os.readlink("/proc/self/ns/net")!=os.environ["OBSERVER_HOST_NETNS"]
assert {x["ifname"] for x in json.loads(subprocess.check_output(["ip","-j","link","show"],text=True))}=={"lo"}
for flags in ([],["-6"]):
    assert not subprocess.check_output(["ip",*flags,"route","show","default"],text=True).strip()
root=work/"p1"
root.mkdir()
acl=root/"acl"
acl.mkdir()
sock=root/"ubus.sock"
processes=[]
counts={}
frames=[]
metadata=[]
deadline=time.monotonic()+35
names=["hostapd.synthetic-a","hostapd.synthetic-b"]
phase_schedule=[0,1,0,2,3,4,5]
cfg=dict(local_mode=True,syslog=False,aggressiveness=0,probe_steering=False,
    assoc_steering=False,band_steering_interval=0,roam_scan_snr=0,roam_trigger_snr=0,
    link_measurement_interval=0,target_measurement_enabled=False,min_snr=0,
    load_kick_enabled=False,suppress_btm_query_replies=True,interfaces=[],
    local_sta_update=500,local_sta_timeout=600)
def start(argv,log,env=None):
    with (root/log).open("w") as f:
        p=subprocess.Popen(argv,stdout=f,stderr=subprocess.STDOUT,env=env)
    processes.append(p)
    return p
def alive():
    assert time.monotonic()<deadline
    assert all(p.poll() is None for p in processes)
def wait(fn,seconds=4):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        alive()
        result=fn()
        if result: return result
        time.sleep(.15)
    raise AssertionError("phase timeout")
def cli(obj,method,args=None):
    alive()
    key=obj+"."+method
    assert key in {"trace.control.churn_next","usteer.local_info","usteer.connected_clients","usteer.get_telemetry","usteer.get_diagnostics"}
    counts[key]=counts.get(key,0)+1
    assert sum(counts.values())<=160
    argv=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
    if args is not None: argv.append(json.dumps(args))
    p=subprocess.run(argv,check=True,capture_output=True,text=True,timeout=2)
    assert len(p.stdout.encode())<=262144
    return json.loads(p.stdout) if p.stdout.strip() else None
def want(epoch):
    phase=phase_schedule[epoch]
    return {n:sorted(f"02:00:00:00:00:{i:02x}" for i in
        ([] if phase in (2,4) else range(16+16*j,32+16*j) if phase==3
         else [1+(1-j if phase==1 else j)])) for j,n in enumerate(names)}
def settle(epoch):
    expected=want(epoch)
    lines=(root/"ap.log").read_text().splitlines()
    if not all(f"CHURN {epoch} {peer} {len(expected[n])}" in lines for peer,n in zip(("A","B"),names)):
        return False
    nodes=cli("usteer","local_info")
    clients=cli("usteer","connected_clients")
    if set(nodes)!=set(names) or set(clients)!=set(names): return False
    if not all(sorted(clients[n])==expected[n] and nodes[n]["n_assoc"]==len(expected[n]) and nodes[n].get("rrm_nr") for n in names): return False
    return nodes,clients
def capture(epoch,label,args=None):
    p=cli("usteer","get_telemetry",args)
    assert p["mode"]=="observation_only"
    assert not p["request_history"]["requests"] and not p["downlink"]
    frames.append(dict(segment="private-r24-capture-1",query=dict(scope="unfiltered"),page=p,epoch=epoch,label=label))
    return p
def verify(p,epoch):
    assert p["pagination"]["uplink"]["offset"]==0 and not p["pagination"]["uplink"]["has_more"]
    actual={n:[] for n in names}
    for row in p["uplink"]:
        actual[row["node"]].append(row["mac"])
    assert {n:sorted(v) for n,v in actual.items()}==want(epoch)
def stop(p):
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=3)
        except subprocess.TimeoutExpired: p.kill();p.wait(timeout=3);raise
try:
    broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
    wait(lambda:sock.is_socket())
    server=start([str(work/"pair"),str(sock)],"ap.log",dict(os.environ,OBSERVER_CHURN_FIXTURE="1"))
    wait(lambda:(root/"ap.log").read_text().startswith("READY "))
    daemon=start([str(work/"r24-build/usteerd"),"-c",json.dumps(cfg)],"daemon.log",
                 dict(os.environ,LD_PRELOAD=str(work/"shim.so"),OBSERVER_TRACE_SOCKET=str(sock)))
    for epoch in range(len(phase_schedule)):
        if epoch: cli("trace.control","churn_next")
        nodes,clients=wait(lambda:settle(epoch))
        metadata.append(dict(epoch=epoch,nodes=nodes,clients=clients))
        verify(capture(epoch,"settled",{"limit":32}),epoch)
        if epoch in (0,2):
            verify(capture(epoch,"reread",{"limit":32}),epoch)
        if epoch==4:
            first=capture(epoch,"partial-first",{"limit":1})
            nextp=capture(epoch,"partial-next",{"limit":1,"uplink_offset":1})
            tail=capture(epoch,"empty-tail",{"limit":1,"uplink_offset":100})
            assert first["pagination"]["uplink"]["has_more"] and nextp["pagination"]["uplink"]["has_more"]
            assert not tail["uplink"] and tail["pagination"]["uplink"]["offset"]==100
    d=cli("usteer","get_diagnostics")["counters"]
    assert all(d[k]==0 for k in ("rpc_ok","rpc_failed","query_replies","band_requests","roam_requests"))
    stop(daemon)
    assert daemon.returncode==0 and "TRACE IP-SEND" not in (root/"daemon.log").read_text()
    calls=[line.split(" ",3)[1:3] for line in (root/"ap.log").read_text().splitlines() if line.startswith("CALL ")]
    allowed={"notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"}
    assert all(p in ("A","B") and m in allowed for p,m in calls),calls
    assert counts["trace.control.churn_next"]==6 and counts["usteer.get_telemetry"]==12
    print(json.dumps(dict(frames=frames,metadata=metadata,counts=counts,ap_calls=len(calls),
        diagnostics=d,scope="synthetic APs, actual r24 daemon, private broker, no RF")))
except BaseException:
    for name in ("broker.log","ap.log","daemon.log"):
        if (root/name).exists(): print(name,(root/name).read_text(),file=sys.stderr)
    raise
finally:
    failures=[]
    for p in reversed(processes):
        try: stop(p)
        except Exception as exc: failures.append(exc)
    if any(p.poll() is None for p in processes):
        raise RuntimeError("private child still alive")
    shutil.rmtree(root)
    if failures: raise RuntimeError("private cleanup failed") from failures[0]
