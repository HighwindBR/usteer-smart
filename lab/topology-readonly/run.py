#!/usr/bin/env python3
"""Actual pinned ubusd, synthetic APs. No production daemon or RF."""
import json
import os
from pathlib import Path
import pwd
import select
import subprocess
import sys
import time

work = Path(sys.argv[1]).resolve()
prefix = work / "prefix"
exe = str(work / "topology")
out = Path(sys.argv[2]).resolve()
assert os.geteuid() == 0
nobody = pwd.getpwnam("nobody")
assert nobody.pw_uid != 0
work.chmod(0o711)
private = work / "private"
private.mkdir(mode=0o711)
acl = private / "acl"
acl.mkdir(mode=0o700)
aclfile = acl / "lab.json"
aclfile.write_text(json.dumps({"user": "nobody", "access": {
    "hostapd.lab_a": {"methods": ["get_status"]},
    "hostapd.lab_b": {"methods": ["get_status"]},
}}))
aclfile.chmod(0o600)
assert aclfile.stat().st_uid == aclfile.stat().st_gid == 0
sock = private / "ubus.sock"
env = dict(os.environ, LD_LIBRARY_PATH=str(prefix / "lib"))
A, B, C = ("hostapd.lab_" + x for x in "abc")
records = []
last_start = None
previous_failed = False

def line(server):
    assert select.select([server.stdout], [], [], 3)[0], "fixture barrier timed out"
    value = server.stdout.readline().decode("ascii").strip()
    assert value and server.poll() is None, value
    return value

def control(server, cmd):
    server.stdin.write(cmd.encode("ascii"))
    server.stdin.flush()
    answer = line(server)
    assert answer.startswith("ACK " + cmd + " "), answer
    return [int(x) for x in answer.split()[2:]]

def collect(label, oracle=False):
    global last_start, previous_failed
    assert label not in {x["label"] for x in records}
    if not oracle and last_start is not None:
        delay = (4 if previous_failed else 2) - (time.monotonic() - last_start)
        if delay > 0:
            time.sleep(delay)
    start = time.monotonic()
    if not oracle:
        last_start = start
    credentials = {} if oracle else dict(user=nobody.pw_uid, group=nobody.pw_gid, extra_groups=[])
    try:
        p = subprocess.run([exe, str(sock), "collect"], env=env, capture_output=True,
                           text=True, timeout=1, check=True, **credentials)
    except (subprocess.TimeoutExpired, subprocess.CalledProcessError) as e:
        if not oracle:
            previous_failed = True
        print("COLLECT ERROR", label, repr(e), getattr(e, "stderr", ""), flush=True)
        raise
    wall = (time.monotonic() - start) * 1000
    if not oracle:
        previous_failed = False
    lines = p.stdout.splitlines()
    assert lines[-1] == "WAIT_AUTHORITY", lines
    assert not p.stderr, p.stderr
    rows = {}
    for row in lines[:-2]:
        tag, path, oid, typ, bssid, freq, status = row.split()
        assert tag == "AP" and path not in rows
        rows[path] = [int(oid), int(typ), bssid, int(freq), status]
    assert 1 <= len(rows) <= 16
    assert lines[-2].startswith("METRICS ")
    metrics = {k: int(v) for k, v in (part.split("=") for part in lines[-2].split()[1:])}
    assert metrics["lookups"] == 2 and metrics["status"] == len(rows)
    assert metrics["calls"] == 2 + len(rows) <= 18
    assert 0 < metrics["payload_bytes"] <= 65536
    assert metrics["cpu_us"] <= 100000 and metrics["hwm_kib"] <= 16384
    assert metrics["wall_us"] <= 1000000
    record = {"label": label, "oracle": oracle, "rows": rows, "metrics": metrics,
              "start_mono": start, "external_wall_ms": wall, "authority": "WAIT_AUTHORITY"}
    records.append(record)
    print("Z TOPO EVIDENCE " + json.dumps(record, sort_keys=True), flush=True)
    return rows

def stop(proc):
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=3)

broker = server = None
with (out / "broker.txt").open("w") as brokerlog, (out / "producer.txt").open("w") as producerlog:
    try:
        broker = subprocess.Popen([str(prefix / "sbin/ubusd"), "-A", str(acl), "-s", str(sock)],
                                  env=env, stdout=brokerlog, stderr=subprocess.STDOUT)
        for _ in range(100):
            assert broker.poll() is None
            if sock.is_socket():
                break
            time.sleep(.05)
        else:
            raise AssertionError("private broker not ready")
        sock.chmod(0o666)
        server = subprocess.Popen([exe, str(sock), "server"], env=env, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=producerlog, bufsize=0)
        assert line(server) == "READY"
        # No extra read control: no consumer launched, no status requests.
        producerlog.flush()
        assert (out / "producer.txt").read_text() == ""
        print("Z PASS baseline_zero_extra_reads WAIT_AUTHORITY", flush=True)

        initial = collect("initial")
        assert set(initial) == {A, B}
        assert all(v[-1] == "ENABLED" for v in initial.values())

        ids = control(server, "+")
        assert ids[2]
        visible = collect("hidden_oracle", oracle=True)
        assert set(visible) == {A, B, C} and visible[C][0] == ids[2]
        hidden = collect("hidden_consumer")
        assert hidden == initial
        assert set(hidden) != set(visible)
        print("Z PASS real_acl_hidden_ap_successful_equal_view_no_authority", flush=True)

        control(server, "-")
        after = collect("after_hidden_removed")
        assert after == initial
        # Two identical visible endpoints surround a transient AP. The oracle
        # sees it while present, but the consumer has no producer continuity.
        ids = control(server, "+")
        transient = collect("transient_oracle", oracle=True)
        assert set(transient) == {A, B, C} and transient[C][0] == ids[2]
        control(server, "-")
        again = collect("after_transient")
        assert again == after
        print("Z PASS transient_ap_equal_endpoint_snapshots_no_continuity", flush=True)

        old = again[A]
        ids = control(server, "R")
        recreated = collect("recreated")
        assert set(recreated) == {A, B} and recreated[B] == again[B]
        assert recreated[A][0] == ids[0] and recreated[A][2:] == old[2:]
        print("Z PASS remove_recreate_same_metadata old_id=%d new_id=%d" % (old[0], ids[0]), flush=True)

        control(server, "D")
        disabled = collect("disabled")
        assert disabled[A][:-1] == recreated[A][:-1] and disabled[A][-1] == "DISABLED"
        assert disabled[B] == recreated[B]
        print("Z PASS disabled_metadata_not_authority", flush=True)
        assert broker.poll() is None and server.poll() is None
        observer = [x for x in records if not x["oracle"]]
        oracle = [x for x in records if x["oracle"]]
        assert len(observer) == 6 and len(oracle) == 2
        assert all(y["start_mono"] - x["start_mono"] >= 2 for x, y in zip(observer, observer[1:]))
        counts = {key: sum(x["metrics"][key] for x in observer) for key in ("lookups", "status", "calls", "payload_bytes")}
        root_counts = {key: sum(x["metrics"][key] for x in oracle) for key in ("lookups", "status", "calls", "payload_bytes")}
        assert counts["lookups"] == 12 and counts["status"] == 12 and counts["calls"] == 24
        assert root_counts["lookups"] == 4 and root_counts["status"] == 6 and root_counts["calls"] == 10
        calls = (out / "producer.txt").read_text().splitlines()
        assert len(calls) == counts["status"] + root_counts["status"]
        assert all(x in {"GET " + a + " {}" for a in (A, B, C)} for x in calls)
        print("Z PASS accounting_no_action " + json.dumps({"observer": counts, "oracle": root_counts,
              "producer_gets": len(calls), "actions": 0}, sort_keys=True), flush=True)
    finally:
        stop(server)
        stop(broker)
        (out / "records.json").write_text(json.dumps(records, indent=2, sort_keys=True) + "\n")
