#!/usr/bin/env python3
"""Real native ubusd/usteerd integration tests; never connects to a live router."""
import json
import os
import pathlib
import subprocess
import sys
import time

work, out = map(pathlib.Path, sys.argv[1:3])
socket = work / "sock" / "ubus.sock"
ubus = work / "prefix/bin/ubus"
ubusd = work / "prefix/sbin/ubusd"
cases = []
os.umask(0o022)

def record(name, **data):
    row = {"case": name, **data}
    cases.append(row)
    print(json.dumps(row, sort_keys=True), flush=True)
    (out / "regression-results.json").write_text(json.dumps(cases, indent=2) + "\n")

def require(ok, name, **data):
    record(name, passed=bool(ok), **data)
    if not ok:
        raise AssertionError(name)

def rpc(method, payload=None, expect_ok=True):
    cmd = [str(ubus), "-s", str(socket), "-t", "3", "call", "usteer", method]
    if payload is not None:
        cmd.append(json.dumps(payload))
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=5)
    record("rpc:" + method, payload=payload, rc=p.returncode, stdout=p.stdout, stderr=p.stderr)
    if expect_ok:
        assert p.returncode == 0, (cmd, p.stderr)
    else:
        assert p.returncode != 0 and "Invalid argument" in p.stderr, (cmd, p.returncode, p.stderr)
    return json.loads(p.stdout) if p.stdout.strip() else None

def cfg():
    return rpc("get_config")

def stop(p):
    if p is not None and p.poll() is None:
        p.terminate()
        try:
            p.wait(timeout=4)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(timeout=4)

def ready(p, args):
    for _ in range(50):
        assert p.poll() is None, "service exited before readiness"
        q = subprocess.run(args, capture_output=True, timeout=5)
        if q.returncode == 0:
            return
        time.sleep(0.1)
    raise AssertionError("service readiness timeout")

def seed():
    rpc("set_config", {
        "local_mode": True, "syslog": False, "debug_level": 2,
        "aggressiveness": 1, "ssid_list": ["lab-ssid"],
        "event_log_types": ["signal_kick", "auth_req_deny"],
        "aggressiveness_mac_list": ["02:00:00:00:00:01,1"],
        "interfaces": [], "band_steering_interval": 120000,
        "roam_scan_snr": 0, "roam_trigger_snr": 0,
        "local_sta_update": 1000, "node_up_script": "/bin/false",
    })
    c = cfg()
    require(c.get("ssid_list") == ["lab-ssid"] and c.get("aggressiveness_mac_list") ==
            ["02:00:00:00:00:01,1"] and set(c.get("event_log_types", [])) ==
            {"signal_kick", "auth_req_deny"}, "seed verified", config=c)
    return c

def baseline_tests():
    c = cfg()
    require(c["aggressiveness"] == 3 and c["band_steering_interval"] == 30000
            and c["roam_scan_snr"] == -65, "baseline defaults", config=c)
    before = seed()
    rpc("update_config", {"aggressiveness": 0})
    after = cfg()
    require(after["aggressiveness"] == 0 and not after.get("ssid_list") and
            not after.get("aggressiveness_mac_list"), "baseline list loss reproduced",
            before=before, after=after)

def uci_fixture_env():
    # Remove only the absolute OpenWrt library imports from a disposable copy.
    # Config source and interface status are fixture inputs; jshn and daemon
    # are real pinned native components. No procd or actual UCI DB is exercised.
    source = work / "candidate/openwrt/usteer-ng/files/etc/init.d/usteer"
    init = work / "uci-init-fixture.sh"
    content = source.read_text()
    for line in (". /lib/functions/network.sh", ". /usr/share/libubox/jshn.sh", ". /lib/functions.sh"):
        assert content.count(line + "\n") == 1
        content = content.replace(line + "\n", ": # fixture import\n")
    init.write_text(content)
    fixture = work / "candidate/tests/uci_profile_fixture.sh"
    env = {**os.environ, "LAB_INIT": str(init),
           "LAB_JSHN": str(work / "libubox/sh/jshn.sh"),
           "PATH": str(work / "prefix/bin") + ":" + os.environ["PATH"]}
    return fixture, env

def managed_startup_tests(dlog):
    # Real candidate daemon + private ubus, actual init command construction,
    # modeled procd/UCI inputs. Not a real service lifecycle or RF test.
    fixture, env = uci_fixture_env()
    exe = work / "candidate-build/usteerd"
    query = [str(ubus), "-s", str(socket), "-t", "1", "call", "usteer", "get_config"]
    base = dict(local_mode=1, syslog=0, aggressiveness=0, probe_steering=0,
                assoc_steering=0, band_steering_interval=0,
                roam_scan_snr=0, roam_trigger_snr=0,
                link_measurement_interval=0, suppress_btm_query_replies=1)

    def launch(values, expect_ok=True):
        p = subprocess.run(["bash", str(fixture)], env={
            **env, "LAB_MODE": "startup-command", "LAB_DAEMON": str(exe),
            **{"UCI_" + k: str(v) for k, v in values.items()}
        }, capture_output=True, timeout=10)
        if not expect_ok and p.returncode:
            require(not p.stdout, "A5 rejected preflight registers no procd command", rc=p.returncode)
            return None
        assert p.returncode == 0, p.stderr
        argv = [os.fsdecode(x) for x in p.stdout.split(b"\0") if x]
        assert argv and argv[0] == str(exe), argv
        return subprocess.Popen(argv, stdout=dlog, stderr=subprocess.STDOUT)

    invalid = dict(base, aggressiveness=2, roam_beacon_req_interval=-1)
    proc = launch(invalid, expect_ok=False)
    if proc is None:
        # Bypass preflight to prove the daemon itself rejects the snapshot.
        proc = subprocess.Popen([str(exe), "-c", json.dumps(invalid)],
                                stdout=dlog, stderr=subprocess.STDOUT)
    try:
        # A rejected managed launch must not expose the operational object
        # with defaults even before any later service_started callback.
        exposed = None
        for _ in range(30):
            q = subprocess.run(query, capture_output=True, text=True, timeout=3)
            if q.returncode == 0:
                exposed = json.loads(q.stdout)
                break
            if proc.poll() is not None:
                break
            time.sleep(0.1)
        require(exposed is None, "A5 invalid managed startup never publishes defaults", config=exposed)
        require(proc.poll() is not None and proc.returncode != 0,
                "A5 invalid managed startup exits nonzero", rc=proc.poll())
    finally:
        stop(proc)

    for malformed in ("not-json", "[]", '{"roam_beacon_req_interval":-1}'):
        p = subprocess.run([str(exe), "-C", malformed],
                           capture_output=True, timeout=5)
        require(p.returncode != 0, "A5 preflight rejects invalid snapshot", payload=malformed)
    for bad in ("abc", "18446744073709551616", "12x"):
        require(launch(dict(base, roam_beacon_req_interval=bad), expect_ok=False) is None,
                "A5 malformed UCI scalar rejected before registration", value=bad)

    proc = launch(dict(base, roam_beacon_req_interval=1500))
    try:
        ready(proc, query)
        actual = cfg()
        require(actual["local_mode"] is True and actual["aggressiveness"] == 0
                and actual["roam_beacon_req_interval"] == 1500,
                "A5 first operational snapshot reflects managed UCI", config=actual)

        def reload(values):
            return subprocess.run(["bash", str(fixture)], env={
                **env, "LAB_MODE": "reload-running", "LAB_UBUS": str(ubus),
                "LAB_SOCKET": str(socket),
                **{"UCI_" + k: str(v) for k, v in values.items()}
            }, capture_output=True, text=True, timeout=15)

        pid = proc.pid
        p = reload(invalid)
        # Pinned native ubus CLI translates a rejected call to -2
        # (shell status 254); OpenWrt's packaged CLI can return status 2.
        # Capture the effective configuration independently of the exit code.
        after = cfg()
        require(p.returncode in (2, 254) and "Invalid argument" in p.stderr
                and proc.poll() is None and proc.pid == pid and after == actual,
                "A5 real init reload rejects invalid UCI and preserves live snapshot",
                rc=p.returncode, stderr=p.stderr, before=actual, after=after)
        p = reload(dict(base, roam_beacon_req_interval=1750))
        require(p.returncode == 0 and proc.poll() is None and proc.pid == pid
                and cfg() == dict(actual, roam_beacon_req_interval=1750),
                "A5 real init reload applies valid UCI without replacing process",
                rc=p.returncode, stderr=p.stderr)
        p = reload(dict(base, roam_beacon_req_interval="abc"))
        require(p.returncode == 2 and proc.poll() is None
                and cfg() == dict(actual, roam_beacon_req_interval=1750),
                "A5 malformed UCI reload rejected before RPC and preserves live snapshot",
                rc=p.returncode, stderr=p.stderr)
    finally:
        stop(proc)
    print("PASS: managed startup rejects invalid config before operational registration", flush=True)

def uci_profile_tests():
    fixture, env = uci_fixture_env()
    base = dict(local_mode=1, syslog=0, aggressiveness=0, probe_steering=0,
                assoc_steering=0, min_snr=0, load_kick_enabled=0,
                roam_scan_snr=0, roam_trigger_snr=0, band_steering_interval=0,
                link_measurement_interval=0, suppress_btm_query_replies=1,
                target_measurement_enabled=0, roam_beacon_req_interval=1500,
                reassociation_delay=17)

    def load(values, expect_ok=True):
        # Ubuntu /bin/sh is dash; pinned jshn uses [[, let and ${x//...}.
        # bash supports these ash extensions in the native lab.
        p = subprocess.run(["bash", str(fixture)], env={
            **env, **{"UCI_" + k: str(v) for k, v in values.items()}
        }, capture_output=True, text=True, timeout=10)
        assert p.returncode == 0, p.stderr
        payload = json.loads(p.stdout)
        require(payload["interfaces"] == ["lab0"] and payload["ssid_list"] == ["lab-ssid"]
                and payload["aggressiveness_mac_list"] == [],
                "init shell fixture interface and list serialization", payload=payload)
        for k, v in values.items():
            require(k in payload and payload[k] == v, "init shell scalar mapping " + k)
        if not expect_ok:
            before = cfg()
            rpc("set_config", payload, expect_ok=False)
            require(cfg() == before, "invalid UCI Beacon interval rejected atomically")
            return before
        rpc("set_config", payload)
        actual = cfg()
        for k, v in values.items():
            require(actual[k] == v, "init payload ubus round trip " + k)
        return actual

    load(base)
    load(dict(base, target_measurement_enabled=1, suppress_btm_query_replies=0,
              roam_beacon_req_interval=0, reassociation_delay=30))
    omitted = {k: v for k, v in base.items() if k not in
               ("target_measurement_enabled", "suppress_btm_query_replies",
                "roam_beacon_req_interval", "reassociation_delay")}
    actual = load(omitted)
    require(not actual["target_measurement_enabled"] and not actual["suppress_btm_query_replies"]
            and actual["roam_beacon_req_interval"] == 2000 and actual["reassociation_delay"] == 30,
            "omitted UCI fields restore daemon defaults")
    for value in (-1, 2147483648, 4294967295):
        load(dict(base, roam_beacon_req_interval=value), expect_ok=False)
    print("PASS: init shell UCI fixture to real jshn and private ubus round trip", flush=True)

def candidate_tests():
    c = cfg()
    require(c["aggressiveness"] == 1 and c["band_steering_interval"] == 0
            and c["roam_scan_snr"] == 0, "candidate safe defaults", config=c)
    require(not c["suppress_btm_query_replies"], "BTM suppression defaults off")
    before = seed()
    rpc("update_config", {"suppress_btm_query_replies": True})
    require(cfg() == dict(before, suppress_btm_query_replies=True), "BTM suppression partial update round trip")
    rpc("update_config", {"suppress_btm_query_replies": "invalid"}, expect_ok=False)
    require(cfg() == dict(before, suppress_btm_query_replies=True), "invalid BTM suppression update atomic")
    rpc("update_config", {"suppress_btm_query_replies": False})
    require(cfg() == before, "BTM suppression opt-out preserves config")
    # A2: zero is full scan; positive delays must fit the signed uloop API.
    for value in (0, 1, 1500, 2000, 2147483647):
        rpc("update_config", {"roam_beacon_req_interval": value})
        require(cfg() == dict(before, roam_beacon_req_interval=value),
                "Beacon interval valid boundary", value=value)
    rpc("update_config", {"roam_beacon_req_interval": before["roam_beacon_req_interval"]})
    for method in ("update_config", "set_config"):
        for value in (2147483648, 4294967295, -1):
            rpc(method, {"roam_beacon_req_interval": value, "debug_level": 3},
                expect_ok=False)
            require(cfg() == before, "invalid Beacon interval rejected atomically",
                    method=method, value=value)
    print("PASS: Beacon interval signed timer bounds and atomic rejection", flush=True)
    d = rpc("get_diagnostics")
    require(d["version"] == "0.2.0-r22" and d["schema_version"] == 1
            and d["history_capacity"] == 128 and d["history"] == []
            and d["clients"] == [] and all(v == 0 for v in d["counters"].values()),
            "diagnostic schema and empty state", diagnostics=d)
    for _ in range(3):
        require(rpc("get_diagnostics") == d, "idle diagnostics reads are non-mutating")
    require(cfg() == before, "diagnostics leaves configuration unchanged")
    telemetry = rpc("get_telemetry")
    require(telemetry["schema_version"] == 1 and telemetry["mode"] == "observation_only"
            and telemetry["uplink"] == [] and telemetry["downlink"] == [], "empty telemetry API", telemetry=telemetry)
    require(telemetry["request_history"]["requests"] == [] and telemetry["request_history"]["capacity"] == 128, "empty measurement request history")
    require(not telemetry["target_measurement_enabled"] and telemetry["target_measurement_trigger"] == "manual_only", "target measurement default disabled")
    require(telemetry["pagination"]["limit_per_array"] == 16 and
            telemetry["pagination"]["max_limit_per_array"] == 32 and
            telemetry["pagination"]["requested_limit_per_array"] == 16 and
            not telemetry["pagination"]["budget_limited"], "default telemetry page limits")
    page = rpc("get_telemetry", {"mac": "02:00:00:00:00:01", "bssid": "04:00:00:00:00:00",
                                "limit": 1, "uplink_offset": 1, "downlink_offset": 2, "request_offset": 3})
    require(all(page["pagination"][k]["offset"] == i and not page["pagination"][k]["has_more"]
                for k, i in (("uplink", 1), ("downlink", 2), ("requests", 3))),
            "filtered telemetry empty pages")
    for bad in ({"limit": 0}, {"limit": 33}, {"limit": -1}, {"limit": "1"},
                {"mac": "invalid"}, {"bssid": "02:00:00:00:00:0g"},
                {"uplink_offset": -1}, {"downlink_offset": "1"}, {"request_offset": -1},
                {"unknown": 1}, {"mac": []}):
        rpc("get_telemetry", bad, expect_ok=False)
    require(cfg() == before, "rejected telemetry arguments leave config unchanged")
    rpc("measure_target", {"address": "invalid", "target_bssid": "04:00:00:00:00:00"}, expect_ok=False)
    require(cfg() == before, "telemetry leaves configuration unchanged")
    rpc("update_config", {"aggressiveness": 0})
    expected = dict(before, aggressiveness=0)
    require(cfg() == expected, "partial scalar update preserves all other fields")
    rpc("update_config", {})
    require(cfg() == expected, "empty update is a no-op")
    rpc("update_config", {"unknown_future_field": "ignored"})
    require(cfg() == expected, "unknown field compatibility")
    rpc("update_config", {"ssid_list": ["one", "two"]})
    expected["ssid_list"] = ["one", "two"]
    require(cfg() == expected, "explicit replacement preserves other fields")
    for payload in [
        {"aggressiveness": 5}, {"aggressiveness": -1}, {"aggressiveness": "1"},
        {"local_sta_update": 0}, {"local_sta_update": -1},
        *({key: value} for key in ("local_sta_timeout", "measurement_report_timeout", "remote_update_interval")
          for value in (0, -1, 2147483648, 4294967295)),
        {"ssid_list": [7]}, {"ssid_list": "bad"},
        {"event_log_types": [False]}, {"interfaces": [1]},
        {"aggressiveness_mac_list": ["bad"]},
        {"aggressiveness_mac_list": ["02:00:00:00:00:01,5"]},
        {"aggressiveness_mac_list": ["02:00:00:00:00:01,1" + "A" * 1024]},
        {"debug_level": 3, "aggressiveness": 99},
    ]:
        rpc("update_config", payload, expect_ok=False)
        require(cfg() == expected, "rejection leaves complete config unchanged", payload=payload)
    rpc("set_config", {"local_mode": True, "ssid_list": ["bad"], "aggressiveness": 99}, expect_ok=False)
    require(cfg() == expected, "invalid full reset does not mutate existing config")
    p = subprocess.run([str(work / "duplicate"), str(socket)], capture_output=True, text=True, timeout=5)
    require(p.returncode == 0, "binary duplicate config, telemetry and invalid Beacon interval RPCs rejected", stdout=p.stdout, stderr=p.stderr)
    require(cfg() == expected, "duplicate rejection leaves config unchanged")
    rpc("update_config", {"ssid_list": [], "aggressiveness_mac_list": [], "event_log_types": []})
    after = cfg()
    require(not after.get("ssid_list") and not after.get("aggressiveness_mac_list")
            and not after["event_log_types"], "explicit empty arrays clear lists")
    for key in ("ssid_list", "aggressiveness_mac_list", "event_log_types"):
        expected.pop(key, None)
        after.pop(key, None)
    require(after == expected, "clearing lists preserves other fields")
    seed()
    rpc("update_config", {"suppress_btm_query_replies": True})
    rpc("set_config", {"local_mode": True, "syslog": False})
    c = cfg()
    require(not c["suppress_btm_query_replies"], "full replacement restores default BTM replies")
    require(c["aggressiveness"] == 1 and c["band_steering_interval"] == 0
            and not c.get("ssid_list") and not c.get("aggressiveness_mac_list"),
            "full replacement resets omitted scalars and owned lists", config=c)
    for _ in range(10):
        rpc("set_config", {"local_mode": True, "syslog": False,
                           "ssid_list": ["repeat"], "aggressiveness_mac_list": ["02:00:00:00:00:01,2"]})
    require(cfg().get("ssid_list") == ["repeat"], "repeated full resets remain responsive")
    uci_profile_tests()

for name, test in [("baseline", baseline_tests), ("candidate", candidate_tests)]:
    broker = daemon = None
    with (out / f"{name}-ubusd.log").open("w") as blog, (out / f"{name}-usteerd.log").open("w") as dlog:
        try:
            broker = subprocess.Popen([str(ubusd), "-A", str(work / "acl"), "-s", str(socket)],
                                      stdout=blog, stderr=subprocess.STDOUT)
            ready(broker, [str(ubus), "-s", str(socket), "-t", "1", "list"])
            if name == "candidate":
                managed_startup_tests(dlog)
            daemon = subprocess.Popen([str(work / f"{name}-build/usteerd")], stdout=dlog, stderr=subprocess.STDOUT)
            ready(daemon, [str(ubus), "-s", str(socket), "-t", "1", "call", "usteer", "get_config"])
            test()
            require(daemon.poll() is None, name + " daemon alive after tests")
        finally:
            stop(daemon)
            stop(broker)
    require("runtime error:" not in (out / f"{name}-usteerd.log").read_text(), name + " UBSan log clean")
record("complete", passed=True)
print("PASS: baseline reproduction and candidate real ubus integration", flush=True)
