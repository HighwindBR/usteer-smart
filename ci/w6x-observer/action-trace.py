#!/usr/bin/env python3
"""First bounded actual-main differential; no real hostapd or RF."""
import copy
import json
import os
import pathlib
import shutil
import subprocess
import sys
import time

work=pathlib.Path(sys.argv[1]).resolve()
prefix=work/"prefix"
env=dict(os.environ, UBSAN_OPTIONS="halt_on_error=1")
common=dict(local_mode=True, syslog=False, aggressiveness=0,
    probe_steering=False, assoc_steering=False, band_steering_interval=0,
    roam_scan_snr=0, roam_trigger_snr=0, link_measurement_interval=0,
    target_measurement_enabled=False, min_snr=0, load_kick_enabled=False,
    suppress_btm_query_replies=True, interfaces=[], local_sta_update=1000)

def stop(p):
    if p is None: return
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(timeout=3)
            raise
def wait_text(path, predicate, procs):
    for _ in range(300):
        for p in procs:
            assert p.poll() is None, (p.args,p.returncode,path.read_text())
        text=path.read_text()
        if predicate(text): return text
        time.sleep(.02)
    raise AssertionError((str(path),path.read_text()))

def read_ledger(sock, positive, started_ms):
    # Read only the existing legacy telemetry API, on this private broker.
    # Keep absolute process-specific times out of cross-process equality,
    # but assert their range and same-process immutability before projection.
    def query():
        p = subprocess.run([str(prefix/"bin/ubus"), "-s", str(sock),
                            "-t", "1", "call", "usteer", "get_telemetry"],
                           capture_output=True, text=True, env=env, check=True,
                           timeout=2)
        return json.loads(p.stdout)
    first, second = query(), query()
    assert first["schema_version"] == second["schema_version"] == 1
    history = first["request_history"]
    assert history == second["request_history"], (first, second)
    assert history["capacity"] == 128
    assert history["overwritten"] == history["evicted_until_ms"] == 0
    rows = history["requests"]
    assert len(rows) == int(positive), (positive, history)
    if positive:
        row = rows[0]
        assert started_ms <= row["sent_ms"] <= first["monotonic_ms"] <= time.monotonic_ns() // 1000000
        assert second["monotonic_ms"] >= first["monotonic_ms"]
        # Explicit golden expectations, not merely equality with r24.
        assert row["id"] == 1 and row["source"] == "link_request", row
        assert row["mac"] == "02:00:00:00:00:01", row
        assert row["rpc_complete"] is True and row["rpc_status"] == 0, row
        assert row["pending_reports"] == 0, row
        assert row["association_invalidated"] is False, row
        assert row["ap_context_invalidated"] is False, row
        # Verify receiver against the independently read legacy AP state.
        p = subprocess.run([str(prefix/"bin/ubus"), "-s", str(sock),
                            "-t", "1", "call", "usteer", "local_info"],
                           capture_output=True, text=True, env=env, check=True,
                           timeout=2)
        ap = json.loads(p.stdout)["hostapd.synthetic"]
        assert row["receiver_bssid"] == ap["bssid"], (row, ap)
    print("LEDGER EVIDENCE", json.dumps(history, sort_keys=True), flush=True)
    return dict(history, requests=[{k:v for k,v in row.items() if k != "sent_ms"}
                                  for row in rows])

def read_kick(sock, kick):
    mac="02:00:00:00:00:01"
    ap="hostapd.synthetic"
    def query(method,args=None):
        cmd=[str(prefix/"bin/ubus"),"-s",str(sock),"-t","1","call","usteer",method]
        if args is not None: cmd.append(json.dumps(args))
        result=subprocess.run(cmd,check=True,capture_output=True,text=True,env=env,timeout=2)
        return json.loads(result.stdout)
    station=query("get_client_info",{"address":mac})["nodes"][ap]
    assert station["stats"]["probe"]=={"requests":1,"blocked_cur":0,"blocked_total":0},station
    assert station["signal"] & 0xffffffff == -90 & 0xffffffff,station
    assert station["connected"]==(kick=="kick-error"),station
    connected=query("connected_clients")[ap]
    assert (mac in connected)==(kick=="kick-error"),connected
    if kick=="kick-error":
        row=connected[mac]
        assert row["roam-state-machine"]["kick-count"]==0,row
        assert row["snr-kick"]["seen-below"]==1,row
    else:
        row=None
    # Only compare stable fields; elapsed ages differ between processes.
    state={"station":station,"connected_member":mac in connected,
           "kick_count":row["roam-state-machine"]["kick-count"] if row else None,
           "seen_below":row["snr-kick"]["seen-below"] if row else None}
    assert query("get_client_info",{"address":mac})["nodes"][ap]==station
    return state

def run(label, exe, mode, positive=False, kick=None):
    assert kick in (None,"kick-ok","kick-error") and not (positive and kick)
    root=work/("trace-"+label)
    root.mkdir()
    sock=root/"ubus.sock"
    acl=root/"acl"
    acl.mkdir()
    broker=ap=daemon=None
    try:
        with (root/"broker.log").open("w") as log:
            broker=subprocess.Popen([str(prefix/"sbin/ubusd"),"-A",str(acl),"-s",str(sock)],
                stdout=log,stderr=subprocess.STDOUT,env=env)
            for _ in range(100):
                assert broker.poll() is None
                if sock.is_socket(): break
                time.sleep(.02)
            else: raise AssertionError("private broker not ready")
            ap_log=root/"ap.log"
            with ap_log.open("w") as out:
                ap_args=[str(work/"observer-trace-ap"),str(sock)]+([kick] if kick else [])
                ap=subprocess.Popen(ap_args,stdout=out,stderr=subprocess.STDOUT,env=env)
                ready=wait_text(ap_log,lambda s:s.startswith("READY "),[broker,ap])
                peer=ready.splitlines()[0].split()[1]
                args=[str(exe)]
                if mode!="legacy":
                    args+=["--lab-socket",str(sock)]
                    if mode!="off": args+=["--observer"]
                    if mode=="scoped": args+=["--observer-scope","hostapd.synthetic"]
                config=dict(common,link_measurement_interval=1000 if positive else 0)
                if kick: config.update(min_snr=-70,min_snr_kick_delay=0)
                args+=["-c",json.dumps(config)]
                daemon_log=root/"daemon.log"
                with daemon_log.open("w") as outd:
                    started_ms=time.monotonic_ns()//1000000
                    daemon=subprocess.Popen(args,stdout=outd,stderr=subprocess.STDOUT,
                        env=dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"),OBSERVER_TRACE_SOCKET=str(sock)))
                    wait_text(ap_log,lambda s:"BARRIER\n" in s,[broker,ap,daemon])
                    ledger=read_ledger(sock,positive,started_ms)
                    kick_state=read_kick(sock,kick) if kick else None
                    stop(daemon)
                    assert daemon.returncode==0,daemon_log.read_text()
                lines=ap_log.read_text().splitlines()
                calls=[]
                blobs=[]
                for line in lines:
                    if line.startswith("CALL "):
                        _,method,payload=line.split(" ",2)
                        calls.append((method,json.loads(payload)))
                    elif line.startswith("BLOB "):
                        _,method,payload=line.split(" ",2)
                        blobs.append((method,bytes.fromhex(payload).hex()))
                assert lines[-1]=="BARRIER",lines
                expected=["notify_response","bss_mgmt_enable","get_clients","get_status",
                          "rrm_nr_set","rrm_nr_get_own"]
                if kick:
                    expected+=["del_client","get_clients"]
                    assert [v for m,v in calls if m=="del_client"]==[
                        {"addr":"02:00:00:00:00:01","reason":1,"deauth":True}],calls
                    assert lines.count("KICK INPUT weak-probe")==1,lines
                    assert [x for x in lines if x.startswith("KICK RPC ")]==[
                        "KICK RPC success" if kick=="kick-ok" else "KICK RPC error"],lines
                else:
                    expected+= (["link_measurement_req"] if positive else [])
                    expected+=["get_clients","get_status","rrm_nr_set","rrm_nr_get_own","get_clients"]
                assert [m for m,_ in calls]==expected,(label,calls,expected)
                assert [m for m,_ in blobs]==expected,(label,blobs,expected)
                trace=[]
                dlog=daemon_log.read_text()
                assert "runtime error:" not in dlog,dlog
                assert "TRACE IP-SEND" not in dlog,dlog
                for line in dlog.splitlines():
                    if not line.startswith("TRACE "): continue
                    words=line.split()
                    if len(words)>=3 and words[1] in ("subscribe","unsubscribe","invoke","async") and words[2]==peer:
                        words[2]="AP"
                    trace.append(" ".join(words))
                assert trace.count("TRACE connect private")==1,trace
                assert trace.count("TRACE lookup hostapd.*")==1,trace
                assert trace.count("TRACE event-handler ubus.object.add")==1,trace
                assert trace.count("TRACE subscribe AP")==1,trace
                assert ("observer-lab: coordinator unavailable (no independent authority)" in dlog)==(mode in ("on","scoped")),dlog
                result={"calls":calls,"blobs":blobs,"api":trace,"ledger":ledger,"kick":kick_state}
                print("TRACE EVIDENCE",label,json.dumps(result,sort_keys=True),flush=True)
                return result
    finally:
        # These directories are created by the root-only disposable supervisor.
        # Stop every child even when one cleanup raises. Remove only our own
        # freshly created per-run directory, preserving failure evidence in CI.
        failures=[]
        for proc in (daemon,ap,broker):
            try: stop(proc)
            except Exception as exc: failures.append(exc)
        if sys.exc_info()[0] is not None or failures:
            for name in ("broker.log","ap.log","daemon.log"):
                f=root/name
                if f.is_file(): print("FAILURE LOG",label,name,f.read_text(),flush=True)
        if any(proc is not None and proc.poll() is None for proc in (daemon,ap,broker)):
            raise RuntimeError("private trace child still running; refusing cleanup")
        shutil.rmtree(root)
        if failures: raise RuntimeError("private trace process cleanup failed") from failures[0]

def equal(expected, actual):
    assert expected==actual,(expected,actual)

def reject_mutation(expected, mutate):
    changed=copy.deepcopy(expected)
    mutate(changed)
    try: equal(expected,changed)
    except AssertionError: return
    raise AssertionError("differential comparator accepted altered trace")

# Independent guards: actual libc calls from a separate harmless test
# process, blocked before sending IP traffic. Verify Unix traffic still
# works in every subsequent actual daemon run.
guardenv=dict(env,LD_PRELOAD=str(work/"observer-trace-shim.so"))
guard=subprocess.run([str(work/"observer-trace-network-control")],
    env=guardenv,capture_output=True,text=True,check=True,timeout=5)
assert guard.stderr.splitlines()==["TRACE IP-SEND sendmsg","TRACE IP-SEND sendto"],guard.stderr
assert guard.stdout.strip()=="NETWORK CONTROL OK",guard.stdout
print("PASS differential guard detects and blocks real IPv4 sendmsg and IPv6 sendto attempts",flush=True)

# Same shared computational core, separately built, no ubus authority or
# production socket. Qualification is synthetic; it is not a live grant.
compute=subprocess.run([str(work/"observer-trace-compute")],
    env=guardenv,capture_output=True,text=True,check=True,timeout=10)
assert not compute.stderr,compute.stderr
assert "PASS lease coordinator synthetic direct renewal qualifies actual shared evaluation" in compute.stdout,compute.stdout
print("COMPUTE EVIDENCE",compute.stdout,flush=True)
print("PASS differential independent qualified synthetic computation makes no traced action calls",flush=True)

frozen=work/"r24-build/usteerd"
legacy=work/"build/usteerd"
lab=work/"build/usteerd-observer-lab"
for positive in (False,True):
    suffix="positive" if positive else "passive"
    baseline=run("r24-"+suffix,frozen,"legacy",positive)
    for label,exe,mode in (("default",legacy,"legacy"),("off",lab,"off"),("on",lab,"on"),("scoped",lab,"scoped")):
        actual=run(label+"-"+suffix,exe,mode,positive)
        equal(baseline,actual)
    if positive:
        assert baseline!=passive
        print("PASS differential actual legacy link measurement positive control; all five traces match",flush=True)
        print("PASS differential nonempty legacy link request ledger, golden RPC completion and immutable reads; all five variants match",flush=True)
    else:
        passive=baseline
        reject_mutation(baseline,lambda t:t["calls"].append(("del_client",{})))
        reject_mutation(baseline,lambda t:t["blobs"].__setitem__(0,("notify_response","00")))
        reject_mutation(baseline,lambda t:t["calls"].reverse())
        reject_mutation(baseline,lambda t:t["api"].append("TRACE subscribe AP"))
        reject_mutation(baseline,lambda t:t["ledger"]["requests"].append({"id":1}))
        print("PASS differential comparator rejects additional action, typed payload mutation, reordered calls and extra subscription",flush=True)
        print("PASS differential actual frozen r24 and four current variants: two AP cycles and held third request",flush=True)

# Real legacy periodic low-signal kick, not Observer authority. Both RPC
# outcomes are exercised on the private socket with a held second poll.
for kick_mode in ("kick-ok","kick-error"):
    baseline=run("r24-"+kick_mode,frozen,"legacy",kick=kick_mode)
    for label,exe,mode in (("default",legacy,"legacy"),("off",lab,"off"),
                           ("on",lab,"on"),("scoped",lab,"scoped")):
        equal(baseline,run(label+"-"+kick_mode,exe,mode,kick=kick_mode))
    print("PASS differential actual legacy low-signal "+kick_mode+
          "; exact del_client bytes and post-RPC association state match all five variants",flush=True)
