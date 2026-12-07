#!/usr/bin/env python3
"""Disposable private ubusd and synthetic hostapd-like object lifecycle."""
import os
import json
import pathlib
import select
import subprocess
import sys
import time

work, out = map(pathlib.Path, sys.argv[1:3])
socket = str(work / "sock" / "reentrancy.sock")
broker = server = None
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",
           UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
try:
    with (out / "reentrancy-broker.log").open("w") as blog, (out / "reentrancy-server.log").open("w") as slog:
        broker = subprocess.Popen([str(work / "prefix/sbin/ubusd"), "-A",
                                   str(work / "acl"), "-s", socket], stdout=blog, stderr=subprocess.STDOUT)
        for _ in range(100):
            assert broker.poll() is None
            if pathlib.Path(socket).exists():
                break
            time.sleep(0.05)
        else:
            raise AssertionError("broker readiness timeout")
        server = subprocess.Popen([str(work / "ubus-reentrancy"), "server", socket],
                                  stdout=subprocess.PIPE, stderr=slog, text=True, env=env)
        assert select.select([server.stdout], [], [], 10)[0], "server readiness timeout"
        assert server.stdout.readline().strip() == "READY", "server not ready"
        # Real RPC against the production object seeded by the fixture.
        def telemetry(payload):
            p = subprocess.run([str(work / "prefix/bin/ubus"), "-s", socket, "-t", "3",
                                "call", "usteer", "get_telemetry", json.dumps(payload)],
                               capture_output=True, text=True, timeout=5)
            assert p.returncode == 0, p.stderr
            return json.loads(p.stdout)
        def rows(data):
            return {"uplink": data["uplink"], "downlink": data["downlink"],
                    "requests": data["request_history"]["requests"]}
        large = telemetry({"limit": 32})
        pg = large["pagination"]
        assert pg["requested_limit_per_array"] == 32
        assert pg["budget_limited"] and 0 < pg["limit_per_array"] < 32
        seen = {k: [] for k in rows(large)}
        offsets = {"uplink_offset": 0, "downlink_offset": 0, "request_offset": 0}
        replies = []
        for _ in range(64):
            data = telemetry(dict(offsets, limit=32))
            replies.append(data)
            pg = data["pagination"]
            all_done = True
            for k, values in rows(data).items():
                page = pg[k]
                offset_key = "request_offset" if k == "requests" else k + "_offset"
                assert page["offset"] == offsets[offset_key]
                assert page["returned"] == len(values)
                seen[k].extend(v["id"] if k == "requests" else v["mac"] for v in values)
                offsets[offset_key] += len(values)
                if page["has_more"]:
                    assert values and page["next_offset"] == offsets[offset_key]
                    all_done = False
            if all_done:
                break
        else:
            raise AssertionError("adaptive pagination did not terminate")
        assert all(len(v) == len(set(v)) == 64 for v in seen.values()), seen
        small = telemetry({"limit": 1})
        assert not small["pagination"]["budget_limited"]
        assert all(len(v) == 1 for v in rows(small).values())
        (out / "adaptive-rpc.json").write_text(json.dumps(replies, indent=2) + "\n")
        print("PASS: A02 real ubus large response, independent continuation and small query recovery", flush=True)
        result = subprocess.run([str(work / "ubus-reentrancy"), "client", socket],
                                capture_output=True, text=True, env=env, timeout=15)
        log = result.stdout + result.stderr
        (out / "reentrancy-test.log").write_text(log)
        print(log, end="", flush=True)
        assert result.returncode == 0, result.returncode
        assert "PASS: real ubus DATA" in log and "PASS: real async request" in log
finally:
    for proc in (server, broker):
        if proc is not None and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
