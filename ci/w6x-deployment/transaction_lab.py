#!/usr/bin/env python3
"""Disposable roots only; real apk, simulated journal interruption boundaries."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

work, out, key = (Path(x).resolve() for x in sys.argv[1:4])
apk = work / "sdk/staging_dir/host/bin/apk"
old = work / "baseline-signed.apk"
new = work / "candidate-signed.apk"
old_version = "usteer-ng-0.0.1-r1"
new_version = "usteer-ng-0.1.0-r4"
results = []
custom = b"config usteer\n\toption network 'lan'\n\toption aggressiveness '1'\n\toption band_steering_interval '120000'\n\tlist ssid_list 'lab-ssid'\n"

def record(name, **fields):
    results.append({"case": name, "passed": True, **fields})
    print(json.dumps(results[-1]), flush=True)
    (out / "deployment-results.json").write_text(json.dumps(results, indent=2) + "\n")

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def atomic(path, content):
    tmp = path.with_name(path.name + ".tmp")
    with tmp.open("wb") as f:
        f.write(content)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)
    fd = os.open(path.parent, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)

def run(root, *args):
    assert root.parent == work and root.name.startswith("root-")
    cmd = [str(apk), "--root", str(root), "--arch", "aarch64_cortex-a53",
           "--no-network", "--no-cache", *map(str, args)]
    p = subprocess.run(cmd, text=True, capture_output=True, timeout=30)
    print("$ " + " ".join(cmd) + "\n" + p.stdout + p.stderr, flush=True)
    if p.returncode:
        raise RuntimeError((p.returncode, cmd, p.stderr))
    return p.stdout

def add(root, *args):
    return run(root, "--force-non-repository", "add", "--no-scripts", "--no-commit-hooks", *args)

def packages(root):
    return sorted(x for x in run(root, "info", "-v").splitlines() if x)

def plan(root, package, direction):
    text = add(root, "--simulate", package)
    changes = [x for x in text.splitlines() if x.startswith("(") and "/" in x.split(")")[0]]
    assert len(changes) == 1, changes
    assert "usteer-ng" in changes[0] and direction in changes[0], changes

def setup(name):
    root = work / ("root-" + name)
    root.mkdir()
    (root / "etc/apk/keys").mkdir(parents=True)
    shutil.copyfile(key, root / "etc/apk/keys/lab.pem")
    (root / "etc/apk/repositories").touch()
    add(root, "--initdb", old, *sorted((work / "dependencies").glob("*.apk")))
    add(root, "usteer")
    config = root / "etc/config/usteer"
    atomic(config, custom)
    tx = work / ("tx-" + name)
    tx.mkdir()
    for label, path in [("config",config),("world",root/"etc/apk/world"),
                        ("init",root/"etc/init.d/usteer")]:
        shutil.copy2(path, tx/label)
    before = packages(root)
    assert old_version in before and new_version not in before
    assert "luci-app-usteer-1-r0" in before
    assert sha(root/"sbin/usteerd") == sha(work/"baseline-extracted/sbin/usteerd")
    atomic(tx/"packages.json", json.dumps(before).encode())
    state(tx, "PREPARED")
    return root, tx

def state(tx, name):
    atomic(tx/"state", (name+"\n").encode())
    print("STATE:", name, flush=True)

def expected(tx):
    before = json.loads((tx/"packages.json").read_text())
    after = sorted(new_version if x == old_version else x for x in before)
    return before, after

def check(root, tx, version):
    before, after = expected(tx)
    assert packages(root) == (before if version == "baseline" else after)
    assert sha(root/"sbin/usteerd") == sha(work/(version+"-extracted")/"sbin/usteerd")
    assert (root/"etc/config/usteer").read_bytes() == (tx/"config").read_bytes()
    assert not (root/"etc/config/usteer.apk-new").exists()
    if version == "baseline":
        assert (root/"etc/apk/world").read_bytes() == (tx/"world").read_bytes()
        assert (root/"etc/init.d/usteer").read_bytes() == (tx/"init").read_bytes()

def restore_config(root, tx):
    atomic(root/"etc/config/usteer", (tx/"config").read_bytes())
    (root/"etc/config/usteer.apk-new").unlink(missing_ok=True)

def upgrade(root, tx, checkpoint):
    plan(root, new, "Upgrading")
    state(tx, "INSTALLING")
    if checkpoint == "before_apk":
        return
    add(root, new)
    if checkpoint == "after_apk":
        return
    restore_config(root, tx)
    check(root, tx, "candidate")
    if checkpoint == "after_config":
        return
    state(tx, "WAIT_CONFIRM")
    if checkpoint == "confirmed":
        state(tx, "CONFIRMED")

def recover(root, tx, manual=False, interrupt=False):
    phase = (tx/"state").read_text().strip()
    if phase == "CONFIRMED" and not manual:
        return
    if phase == "ROLLED_BACK":
        check(root, tx, "baseline")
        return
    assert phase in {"PREPARED","INSTALLING","WAIT_CONFIRM","CONFIRMED","ROLLING_BACK","RECOVERY_FAILED"}
    before, after = expected(tx)
    current = packages(root)
    if current not in (before, after):
        state(tx, "RECOVERY_FAILED")
        raise RuntimeError("unrelated package drift")
    state(tx, "ROLLING_BACK")
    if current == after:
        plan(root, old, "Downgrading")
        add(root, old)
    if interrupt:
        return
    restore_config(root, tx)
    shutil.copy2(tx/"init", root/"etc/init.d/usteer")
    atomic(root/"etc/apk/world", (tx/"world").read_bytes())
    check(root, tx, "baseline")
    state(tx, "ROLLED_BACK")

for phase in ("before_apk", "after_apk", "after_config", "waiting", "confirmed"):
    root, tx = setup(phase)
    upgrade(root, tx, phase)
    if phase == "confirmed":
        recover(root, tx)
        assert (tx/"state").read_text().strip() == "CONFIRMED"
        check(root, tx, "candidate")
        record("confirmed survives automatic recovery")
        recover(root, tx, manual=True)
    else:
        recover(root, tx)
    check(root, tx, "baseline")
    recover(root, tx)
    record("recover_" + phase, state="ROLLED_BACK")

root, tx = setup("rollback-interrupted")
upgrade(root, tx, "waiting")
recover(root, tx, interrupt=True)
assert (tx/"state").read_text().strip() == "ROLLING_BACK"
recover(root, tx)
record("recovery idempotent after interrupted downgrade")

root, tx = setup("drift")
upgrade(root, tx, "waiting")
run(root, "del", "--no-scripts", "--no-commit-hooks", "luci-app-usteer")
drift = packages(root)
world = (root/"etc/apk/world").read_bytes()
try:
    recover(root, tx)
except RuntimeError as exc:
    assert str(exc) == "unrelated package drift"
else:
    raise AssertionError("drift recovery was not rejected")
assert packages(root) == drift and (root/"etc/apk/world").read_bytes() == world
assert (tx/"state").read_text().strip() == "RECOVERY_FAILED"
record("unrelated package drift refused without restore")
print("PASS: signed same-name upgrade/downgrade, confirmed rollback and interrupted-state recovery")
