#!/usr/bin/env python3
"""Run one native fixture against an explicitly private ubus socket."""
import os
import json
import pathlib
import subprocess
import sys
import time

work = pathlib.Path(sys.argv[1])
sock = work / "observer.sock"
acl = work / "acl"
acl.mkdir()
log = work / "broker.log"
with log.open("w") as output:
    broker = subprocess.Popen(
        [str(work / "prefix/sbin/ubusd"), "-A", str(acl), "-s", str(sock)],
        stdout=output, stderr=subprocess.STDOUT,
    )
    try:
        for _ in range(100):
            if broker.poll() is not None:
                raise RuntimeError(f"private ubusd exited: {broker.returncode}")
            if sock.is_socket():
                break
            time.sleep(0.05)
        else:
            raise RuntimeError("private ubusd socket startup deadline")
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",
                   UBSAN_OPTIONS="halt_on_error=1")
        subprocess.run([str(work / "observer-lifetime-callback"), str(sock)],
                       env=env, check=True, timeout=30)
        for mode in ("ap-oom", "ap-capacity", "ap-replacement", "downlink", "downlink-capacity"):
            subprocess.run([str(work / "observer-lifetime-callback"), str(sock), mode],
                           env=env, check=True, timeout=30)
        # Distinct server/client processes; no hostapd or RF.
        async_exe = str(work / "observer-async-callback")
        for server_mode, client_mode in (("server", "client"),
                                         ("topology-server", "topology-client"),
                                         ("topology-server", "capture-client"),
                                         ("topology-server", "overlap-client"),
                                         ("topology-server", "report-client"),
                                         ("topology-server", "boundary-client"),
                                         ("topology-server", "fault-client"),
                                         ("topology-server", "stop-client"),
                                         ("topology-server", "scope-extra"),
                                         ("topology-server", "scope-missing"),
                                         ("topology-server", "scope-disabled"),
                                         ("server", "scope-startup-context"),
                                         ("server", "scope-config-boundary"),
                                         ("server", "scope-event-boundary")):
            with (work / (server_mode + ".log")).open("w+") as server_log:
                server = subprocess.Popen([async_exe, server_mode, str(sock)],
                                          stdout=server_log, stderr=subprocess.STDOUT, env=env)
                try:
                    for _ in range(100):
                        assert server.poll() is None
                        server_log.seek(0)
                        if "READY" in server_log.read():
                            break
                        time.sleep(0.05)
                    else:
                        raise AssertionError("async fixture server not ready")
                    subprocess.run([async_exe, client_mode, str(sock)], env=env,
                                   check=True, timeout=30)
                finally:
                    if server.poll() is None:
                        server.terminate()
                        try:
                            server.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            server.kill()
                            server.wait(timeout=3)
                    server_log.seek(0)
                    print(server_log.read(), end="", flush=True)
        subprocess.run([async_exe, "empty-client", str(sock)], env=env,
                       check=True, timeout=30)
        # Actual daemon main, empty private topology; no hostapd/RF or live device.
        # All legacy measurement/steering options remain disabled in test config.
        config = json.dumps(dict(local_mode=True, syslog=False, aggressiveness=0,
                                 probe_steering=False, assoc_steering=False,
                                 band_steering_interval=0, roam_scan_snr=0,
                                 roam_trigger_snr=0, link_measurement_interval=0,
                                 target_measurement_enabled=False, min_snr=0,
                                 load_kick_enabled=False, suppress_btm_query_replies=True,
                                 interfaces=[]))
        lab = str(work / "build/usteerd-observer-lab")
        legacy = str(work / "build/usteerd")
        fault = str(work / "observer-session-fault")
        prefix = [str(work / "prefix/bin/ubus"), "-s", str(sock), "-t", "1"]
        def cli(*args):
            return subprocess.run(prefix + list(args), capture_output=True,
                                  text=True, timeout=3)
        def absent():
            q = cli("list", "usteer")
            assert not q.stdout.strip(), q.stdout
        def reject(exe, args, env_override=None, expected=None, exact=None):
            p = subprocess.run([exe] + args, capture_output=True, text=True,
                               env=env_override or env, timeout=5)
            assert p.returncode > 0, (p.returncode, p.stderr)
            if exact is not None:
                assert p.returncode == exact, p
            if expected:
                assert expected in p.stderr, p.stderr
            assert "session started" not in p.stderr
            absent()
        activation = ["--lab-socket", str(sock), "--observer", "-c"]
        reject(legacy, activation + [config], expected="Usage:")
        reject(lab, ["--observer"], expected="Usage:")
        reject(lab, ["--lab-socket", "relative.sock", "--observer", "-c", config],
               expected="Usage:")
        reject(fault, activation + [config], expected="session unavailable", exact=2)
        for invalid_scope in ("", "hostapd.*", "hostapd.a,hostapd.a"):
            reject(fault, activation[:-1] + ["--observer-scope", invalid_scope, "-c", config],
                   dict(env, TEST_NO_ENTROPY_CALL="1"), expected="invalid scope configuration", exact=2)
        reject(legacy, activation[:-1] + ["--observer-scope", "hostapd.synthetic", "-c", config],
               expected="Usage:")
        reject(fault, activation[:-1] + ["--observer-scope", "hostapd.synthetic", "-c", config],
               expected="session unavailable", exact=2)
        print("PASS actual main scoped CLI rejects malformed inputs pre-entropy/connect; legacy rejects scoped form", flush=True)
        reject(fault, activation + ["not-json"], dict(env, TEST_NO_ENTROPY_CALL="1"),
               expected="invalid startup JSON", exact=2)
        invalid = json.dumps(dict(json.loads(config), aggressiveness=99))
        reject(fault, activation + [invalid], dict(env, TEST_NO_ENTROPY_CALL="1"),
               expected="startup configuration rejected", exact=2)
        preflight = subprocess.run([fault, "-C", config], capture_output=True, text=True,
                                   env=dict(env, TEST_NO_ENTROPY_CALL="1"), timeout=5)
        assert preflight.returncode == 0, preflight.stderr
        absent()
        print("PASS actual main refuses legacy/implicit activation, entropy failure and invalid config pre-connect", flush=True)

        def process_run(enabled, scoped=False):
            args = ["--lab-socket", str(sock)] + (["--observer"] if enabled else [])
            if scoped:
                args += ["--observer-scope", "hostapd.synthetic"]
            p = subprocess.Popen([lab] + args + ["-c", config],
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                 text=True, env=env)
            try:
                for _ in range(50):
                    assert p.poll() is None, p.communicate()
                    q = cli("call", "usteer", "get_config")
                    if q.returncode == 0:
                        actual = json.loads(q.stdout)
                        break
                    time.sleep(0.05)
                else:
                    raise AssertionError("actual main never registered")
                q = cli("call", "usteer", "get_telemetry")
                assert q.returncode == 0, q.stderr
                telemetry = json.loads(q.stdout)
                assert telemetry["schema_version"] == 1
                assert not telemetry["uplink"] and not telemetry["downlink"]
                objects = cli("list")
                assert objects.returncode == 0
                assert not any("observer" in name.lower() for name in objects.stdout.splitlines())
                return actual, sorted(telemetry.keys())
            finally:
                if p.poll() is None:
                    p.terminate()
                try:
                    stdout, stderr = p.communicate(timeout=5)
                except subprocess.TimeoutExpired:
                    p.kill()
                    stdout, stderr = p.communicate(timeout=3)
                    raise
                assert p.returncode == 0, (p.returncode, stdout, stderr)
                assert ("observer-lab: session started" in stderr) == enabled, stderr
                assert ("observer-lab: session stopped" in stderr) == enabled, stderr
                assert ("observer-lab: coordinator unavailable (no independent authority)" in stderr) == enabled, stderr
                assert ("observer-lab: coordinator terminal" in stderr) == enabled, stderr
                assert "runtime error:" not in stderr, stderr
                if scoped:
                    assert "expected scope unavailable (no continuity authority)" in stderr, stderr
                absent()
        off = process_run(False)
        assert off == process_run(True) == process_run(True) == process_run(True, scoped=True)
        print("PASS actual main scoped startup on empty broker remains unavailable without changing legacy config/schema", flush=True)
        print("PASS actual main default-off, two fresh enabled processes and graceful shutdown; same legacy config/schema", flush=True)
        # Final destructive test affects ONLY this disposable private broker.
        # Keep server and client separate; terminate broker after verified capture.
        with (work / "loss-server.log").open("w+") as server_log, \
             (work / "loss-client.log").open("w+") as client_log:
            server = subprocess.Popen([async_exe, "server", str(sock)],
                                      stdout=server_log, stderr=subprocess.STDOUT, env=env)
            client = None
            try:
                for _ in range(100):
                    assert server.poll() is None
                    server_log.seek(0)
                    if "READY" in server_log.read():
                        break
                    time.sleep(0.05)
                else:
                    raise AssertionError("loss fixture server not ready")
                client = subprocess.Popen([async_exe, "transport-client", str(sock)],
                                          stdout=client_log, stderr=subprocess.STDOUT, env=env)
                for _ in range(100):
                    assert client.poll() is None
                    client_log.seek(0)
                    if "LOSS_READY" in client_log.read():
                        break
                    time.sleep(0.05)
                else:
                    raise AssertionError("loss fixture client not ready")
                broker.terminate()
                broker.wait(timeout=3)
                assert client.wait(timeout=8) == 0
            finally:
                for proc in (client, server):
                    if proc is not None and proc.poll() is None:
                        proc.terminate()
                        try:
                            proc.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            proc.kill()
                            proc.wait(timeout=3)
                for handle in (server_log, client_log):
                    handle.seek(0)
                    print(handle.read(), end="", flush=True)
    finally:
        if broker.poll() is None:
            broker.terminate()
            try:
                broker.wait(timeout=3)
            except subprocess.TimeoutExpired:
                broker.kill()
                broker.wait(timeout=3)
        output.flush()
        print(log.read_text(), end="", flush=True)
