#!/usr/bin/env python3
"""Disposable private ubusd and synthetic hostapd-like object lifecycle."""
import os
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
