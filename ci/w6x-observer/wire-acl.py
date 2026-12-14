#!/usr/bin/env python3
"""Actual pinned ubusd direct numeric-ID ACL, disposable private socket.
Not rpcd, not the real daemon object, no system ACL/account modifications."""
import json
import os
import pathlib
import pwd
import subprocess
import sys
import tempfile
import time

work = pathlib.Path(sys.argv[1]).resolve()
assert os.geteuid() == 0
allowed = pwd.getpwnam("nobody")
denied = pwd.getpwnam("daemon")
assert allowed.pw_uid and denied.pw_uid and allowed.pw_uid != denied.pw_uid
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",
           UBSAN_OPTIONS="halt_on_error=1")
exe = str(work / "observer-wire-acl")
# Only ephemeral CI directories, execute/traverse but no listing by non-root.
work.chmod(0o711)
with tempfile.TemporaryDirectory(prefix="acl-", dir=work) as name:
    private = pathlib.Path(name)
    private.chmod(0o711)
    acl = private / "acl"
    acl.mkdir(mode=0o700)
    config = acl / "observer.json"
    config.write_text(json.dumps({"user": allowed.pw_name, "access": {
        "observer.lab.fixture": {"methods": ["get_observer"]}}}))
    config.chmod(0o600)
    assert config.stat().st_uid == config.stat().st_gid == 0
    sock = private / "ubus.sock"
    with (private / "broker.log").open("w+") as broker_log:
        broker = subprocess.Popen([str(work / "prefix/sbin/ubusd"), "-A", str(acl),
                                   "-s", str(sock)], env=env,
                                  stdout=broker_log, stderr=subprocess.STDOUT)
        try:
            for _ in range(100):
                assert broker.poll() is None
                if sock.exists():
                    break
                time.sleep(0.05)
            else:
                raise AssertionError("private ACL broker not ready")
            sock.chmod(0o666)
            def run_server(mode):
                with (private / (mode + ".log")).open("w+") as log:
                    srv = subprocess.Popen([exe, "server", str(sock), mode], env=env,
                                           stdout=log, stderr=subprocess.STDOUT)
                    try:
                        for _ in range(100):
                            assert srv.poll() is None
                            log.seek(0)
                            ready = [x for x in log.read().splitlines() if x.startswith("READY ")]
                            if ready:
                                obj = ready[0].split()[1]
                                break
                            time.sleep(0.05)
                        else:
                            raise AssertionError("ACL fixture server not ready")
                        def call(user, method, variant, expected):
                            credentials = {} if user is None else dict(
                                user=user.pw_uid, group=user.pw_gid, extra_groups=[])
                            subprocess.run([exe, "client", str(sock), obj, method, variant, expected],
                                           env=env, check=True, timeout=8, **credentials)
                        if mode == "synthetic":
                            for variant in ("empty", "duplicate", "spoof"):
                                call(denied, "get_observer", variant, "denied")
                            call(allowed, "probe", "empty", "denied")
                            call(allowed, "get_observer", "empty", "data")
                            call(allowed, "get_observer", "duplicate", "invalid")
                            call(allowed, "get_observer", "spoof", "invalid")
                            call(None, "probe", "empty", "probe")
                            gets, probes = 3, 1
                        else:
                            call(denied, "get_observer", "empty", "denied")
                            call(allowed, "get_observer", "empty", "unavailable")
                            gets, probes = 1, 0
                        log.seek(0)
                        lines = log.read().splitlines()
                        assert lines.count("GET") == gets and lines.count("PROBE") == probes, lines
                    finally:
                        if srv.poll() is None:
                            srv.terminate()
                        try:
                            code = srv.wait(timeout=5)
                        except subprocess.TimeoutExpired:
                            srv.kill()
                            srv.wait(timeout=5)
                            raise
                        log.seek(0)
                        result = log.read()
                        print(result, end="", flush=True)
                        assert code == 0 and "runtime error:" not in result and "AddressSanitizer" not in result, (code, result)
            run_server("synthetic")
            print("PASS private ubusd actual non-root method ACL denies direct ID and spoof before handler; read allowed and other method denied", flush=True)
            print("PASS private ubusd authorized raw duplicate and spoof rejected with no DATA; synthetic positive read and root probe", flush=True)
            run_server("unavailable")
            print("PASS private ubusd allowed read without authority returns NO_DATA, denied user still blocked before handler", flush=True)
        finally:
            if broker.poll() is None:
                broker.terminate()
            broker.wait(timeout=5)
