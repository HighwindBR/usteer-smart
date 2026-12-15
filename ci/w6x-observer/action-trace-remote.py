#!/usr/bin/env python3
"""Actual-main IPv4 remote lifecycle. Mandatory isolated virtual network, no RF."""
import json
import os
import pathlib
import shutil
import socket
import subprocess
import sys
import time

work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
env=dict(os.environ,UBSAN_OPTIONS="halt_on_error=1")
host_ns=os.environ["OBSERVER_HOST_NETNS"]
netns=os.readlink("/proc/self/ns/net")
assert netns!=host_ns and netns.startswith("net:["),(host_ns,netns)
assert [name for _,name in socket.if_nameindex()]==["lo"]
def ip(*args):
    subprocess.run(["ip",*args],check=True,timeout=3)
ip("link","set","dev","lo","up")
def wildcard():
    return socket.getaddrinfo("0.0.0.0",16720,socket.AF_INET,socket.SOCK_DGRAM,0,
                              socket.AI_ADDRCONFIG|socket.AI_PASSIVE|socket.AI_NUMERICHOST)
# Pinned libubox usock() uses AI_ADDRCONFIG. glibc does not consider
# loopback an IPv4-configured interface for that flag. Prove the failure
# before adding an entirely internal virtual link; never use host networking.
try:
    before=wildcard()
except socket.gaierror as e:
    before=[]
    print("REMOTE ADDRCONFIG before",e.errno,flush=True)
else:
    print("REMOTE ADDRCONFIG before already resolved",flush=True)
ip("link","add","obs-lab0","type","veth","peer","name","obs-lab1")
ip("addr","add","192.0.2.1/32","dev","obs-lab0")
ip("link","set","dev","obs-lab0","up")
ip("link","set","dev","obs-lab1","up")
def isolated():
    assert os.readlink("/proc/self/ns/net")==netns!=host_ns
    assert {name for _,name in socket.if_nameindex()}=={"lo","obs-lab0","obs-lab1"}
    links=json.loads(subprocess.check_output(["ip","-j","-d","link","show"],text=True))
    by={l["ifname"]:l for l in links}
    assert set(by)=={"lo","obs-lab0","obs-lab1"},by
    for a,b in (("obs-lab0","obs-lab1"),("obs-lab1","obs-lab0")):
        row=by[a]
        assert row["linkinfo"]["info_kind"]=="veth",row
        assert "link_netnsid" not in row,row
        assert row["ifindex"]==socket.if_nametoindex(a),row
        # iproute2 may emit a resolved local peer name ("link") instead
        # of the numeric "link_index". Require at least one; if both
        # are present, both must agree. Never accept an absent peer.
        assert "link" in row or "link_index" in row,by
        if "link" in row:
            assert row["link"]==b,by
            assert socket.if_nametoindex(row["link"])==by[b]["ifindex"],by
        if "link_index" in row:
            assert row["link_index"]==by[b]["ifindex"],by
    for family in ("-4","-6"):
        routes=subprocess.check_output(["ip",family,"route","show","default"],text=True)
        assert not routes.strip(),routes
    return {a:{k:by[a][k] for k in ("ifindex","link","link_index") if k in by[a]}
            for a in ("obs-lab0","obs-lab1")}
print("REMOTE PEERS",json.dumps(isolated(),sort_keys=True),flush=True)
after=wildcard()
assert any(row[4]==("0.0.0.0",16720) for row in after),after
with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as preflight:
    preflight.bind(("0.0.0.0",16720))
print("REMOTE ISOLATION internal veth pair, distinct network namespace, no default routes; ADDRCONFIG wildcard bind verified",flush=True)

names=["hostapd.synthetic-a","hostapd.synthetic-b"]
macs=["02:00:00:00:00:01","02:00:00:00:00:02"]
remote_names=["127.0.0.1#synthetic-remote-one","127.0.0.1#synthetic-remote-two"]
remote_macs=["02:00:00:00:00:41","02:00:00:00:00:42"]
host_ids=[0x13572468,0x24681357]
interval=1500
port=16720
config=dict(local_mode=True,ipv6=False,syslog=False,aggressiveness=0,
    probe_steering=False,assoc_steering=False,band_steering_interval=0,
    roam_scan_snr=0,roam_trigger_snr=0,link_measurement_interval=0,
    target_measurement_enabled=False,min_snr=0,load_kick_enabled=False,
    suppress_btm_query_replies=True,interfaces=["lo"],local_sta_update=30000,
    remote_update_interval=interval,remote_node_timeout=20)

def stop(p):
    if p is None or p.poll() is not None: return
    p.terminate()
    try: p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill();p.wait(timeout=3);raise

def run(label,exe,mode):
    root=work/("trace-remote-"+label);root.mkdir()
    acl=root/"acl";acl.mkdir()
    sock=root/"ubus.sock"
    broker=server=daemon=None
    deadline=time.monotonic()+20
    def wait(check):
        while time.monotonic()<deadline:
            for p in (broker,server,daemon):
                if p is not None: assert p.poll() is None,(label,p.args,p.returncode)
            value=check()
            if value: return value
            time.sleep(.02)
        raise AssertionError((label,"remote phase deadline"))
    def read(log): return (root/log).read_text()
    def start(args,log,childenv=env):
        with (root/log).open("w") as f:
            p=subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT,env=childenv)
        assert os.readlink(f"/proc/{p.pid}/ns/net")==netns
        return p
    def cli(obj,method,args=None):
        cmd=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call",obj,method]
        if args is not None: cmd.append(json.dumps(args))
        p=subprocess.run(cmd,capture_output=True,text=True,env=env,check=True,timeout=3)
        return json.loads(p.stdout) if p.stdout.strip() else None
    def query(method): return cli("usteer",method)
    def ctrl(method): cli("trace.control",method)
    def attempts(): return read("daemon.log").count("TRACE IP-SEND sendmsg\n")
    def bound():
        # Correlate kernel UDP table inode with this exact daemon's FDs.
        fds=set()
        for f in pathlib.Path(f"/proc/{daemon.pid}/fd").iterdir():
            try: fds.add(os.readlink(f))
            except FileNotFoundError: pass
        hits=[]
        for line in pathlib.Path(f"/proc/{daemon.pid}/net/udp").read_text().splitlines()[1:]:
            a=line.split()
            if int(a[1].split(":")[1],16)==port and f"socket:[{a[9]}]" in fds:
                hits.append(a[9])
        assert len(hits)<=1,hits
        return hits
    def local_only():
        assert not bound() and not query("remote_info") and not query("remote_hosts")
        clients=query("get_clients")
        assert all(n in clients[m] for m,n in zip(macs,names)),clients
        assert not any(m in clients for m in remote_macs),clients
        assert not any("#" in n for nodes in clients.values() for n in nodes),clients
    def inject(phase):
        isolated()
        data=subprocess.check_output([str(work/"observer-trace-remote-packet"),phase],env=env,timeout=3)
        assert 0<len(data)<4096
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as tx:
            tx.bind(("127.0.0.1",0))
            assert tx.sendto(data,("127.0.0.1",port))==len(data)
    def remote_state(i):
        nodes=query("remote_info")
        assert list(nodes)==[remote_names[i]],nodes
        n=nodes[remote_names[i]]
        assert n["bssid"]==f"02:00:00:00:01:{0x41+i:02x}" and n["ssid"]=="synthetic",n
        assert [n[k] for k in ("freq","channel","op_class","n_assoc","max_assoc")]==[5180,36,115,1,16],n
        hosts=query("remote_hosts")
        assert hosts=={"127.0.0.1":{"id":host_ids[i]}},hosts
        clients=query("get_clients")
        sta=clients[remote_macs[i]]
        assert list(sta)==[remote_names[i]],sta
        assert sta[remote_names[i]]["connected"] is True
        assert sta[remote_names[i]]["signal"]&0xffffffff==-57&0xffffffff,sta
        assert remote_macs[1-i] not in clients
        assert all(n in clients[m] for m,n in zip(macs,names)),clients
        return {"nodes":nodes,"hosts":hosts,"station":sta}
    def toggle(local):
        cli("usteer","update_config",{"local_mode":local})
        assert query("get_config")["local_mode"] is local
    def probe(phase,suffix):
        ctrl("remote_probe_"+phase)
        mac="02:00:00:00:00:"+suffix
        row=cli("usteer","get_client_info",{"address":mac})["nodes"][names[0]]
        assert row["stats"]["probe"]=={"requests":1,"blocked_cur":0,"blocked_total":0},row
        assert row["signal"]&0xffffffff==-65&0xffffffff,row
        assert row["connected"] is False,row
        return row
    try:
        broker=start([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],"broker.log")
        wait(lambda:sock.is_socket())
        server=start([str(work/"observer-trace-pair-ap"),str(sock)],"ap.log")
        wait(lambda:read("ap.log").startswith("READY "))
        args=[str(exe)]
        if mode!="legacy":
            args+=["--lab-socket",str(sock)]
            if mode!="off": args+=["--observer"]
            if mode=="scoped": args+=["--observer-scope",",".join(names)]
        args+=["-c",json.dumps(config)]
        daemon=start(args,"daemon.log",dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"),
                     OBSERVER_TRACE_SOCKET=str(sock)))
        wait(lambda:all("HELD "+p+"\n" in read("ap.log") for p in ("A","B")))
        ctrl("release_a")
        wait(lambda:query("local_info")[names[0]].get("rrm_nr"))
        ctrl("release_b")
        wait(lambda:query("local_info")[names[1]].get("rrm_nr"))
        local_only()
        assert attempts()==0
        toggle(False)
        first_socket=wait(bound)[0]
        wait(lambda:attempts()>=1)
        inject("first")
        wait(lambda:bool(query("remote_info")))
        first=remote_state(0)
        # Observe at least one periodic attempt with no control input.
        n=attempts()
        wait(lambda:attempts()>n)
        active_probe=probe("active","04")
        toggle(True)
        local_only()
        n=attempts()
        local_probe=probe("local","05")
        inject("second") # no bound receiver in local mode
        until=time.monotonic()+2*interval/1000+0.1
        while time.monotonic()<until:
            local_only()
            assert attempts()==n
            assert daemon.poll() is None
            time.sleep(.05)
        toggle(True) # idempotent local reconfiguration
        local_only()
        assert attempts()==n
        toggle(False)
        second_socket=wait(bound)[0]
        assert second_socket!=first_socket,(first_socket,second_socket)
        wait(lambda:attempts()>n)
        inject("second")
        wait(lambda:bool(query("remote_info")))
        second=remote_state(1)
        recovered_probe=probe("recovered","06")
        toggle(True)
        local_only()
        assert not query("get_telemetry")["request_history"]["requests"]
        stop(daemon);assert daemon.returncode==0,read("daemon.log")
        log=read("daemon.log")
        assert "runtime error:" not in log and "TRACE IP-SEND sendto" not in log,log
        assert ("observer-lab: coordinator unavailable (no independent authority)" in log)==(mode in ("on","scoped")),log
        lines=read("ap.log").splitlines()
        ap_calls=[x.split(" ",3)[1:3] for x in lines if x.startswith("CALL ")]
        expected=["notify_response","bss_mgmt_enable","get_clients","get_status","rrm_nr_set","rrm_nr_get_own"]
        for p in ("A","B"):
            assert [m for peer,m in ap_calls if peer==p]==expected,(p,ap_calls)
        state={"first":first,"second":second,"probes":[active_probe,local_probe,recovered_probe],
               "periodic_attempt":True,"local_attempt_delta":0,"socket_reopened":True,
               "final_remote_empty":True,"ledger":[]}
        print("REMOTE EVIDENCE",label,json.dumps(state,sort_keys=True),flush=True)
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
            raise RuntimeError("private remote child still running; refusing cleanup")
        shutil.rmtree(root)
        if failures: raise RuntimeError("private remote cleanup failed") from failures[0]

baseline=run("r24",work/"r24-build/usteerd","legacy")
for label,exe,mode in (("default",work/"build/usteerd","legacy"),
                       ("off",work/"build/usteerd-observer-lab","off"),
                       ("on",work/"build/usteerd-observer-lab","on"),
                       ("scoped",work/"build/usteerd-observer-lab","scoped")):
    actual=run(label,exe,mode)
    assert actual==baseline,(label,baseline,actual)
print("PASS differential isolated real IPv4 remote receive, periodic attempt, local purge/socket close, silence and reactivation across five variants",flush=True)
