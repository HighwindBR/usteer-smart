#!/usr/bin/env python3
"""Real signed APK operations through the shared POSIX-shell transaction engine."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

work, out, key = (Path(x).resolve() for x in sys.argv[1:4])
repo = Path(__file__).resolve().parents[2]
apk = work / "sdk/staging_dir/host/bin/apk"
results = []
old = "usteer-ng-0.0.1-r1"
new = "usteer-ng-0.1.0-r4"

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def run(root, *args):
    return subprocess.check_output([str(apk), "--root", str(root), "--arch",
        "aarch64_cortex-a53", "--no-network", "--no-cache", *map(str, args)], text=True)

def packages(root):
    return sorted(run(root, "info", "-v").splitlines())

def setup(name):
    root, tx = work/("root-shell-"+name), work/("tx-shell-"+name)
    root.mkdir(); tx.mkdir()
    (root/"etc/apk/keys").mkdir(parents=True)
    shutil.copyfile(key, root/"etc/apk/keys/lab.pem")
    (root/"etc/apk/repositories").touch()
    # Mirror actual installation: original unsigned baseline, then signed upgrade
    # and signed rollback. Only setup uses allow-untrusted.
    run(root, "--allow-untrusted", "--force-non-repository", "add", "--initdb",
        "--no-scripts", "--no-commit-hooks", work/"baseline.apk",
        *sorted((work/"dependencies").glob("*.apk")))
    run(root, "--force-non-repository", "add", "--no-scripts", "--no-commit-hooks", "usteer")
    (root/"etc/config/usteer").write_text("config usteer\n\toption aggressiveness '1'\n\tlist ssid_list 'lab'\n")
    shutil.copyfile(work/"baseline-signed.apk", tx/"baseline.apk")
    shutil.copyfile(work/"candidate-signed.apk", tx/"candidate.apk")
    shutil.copyfile(key, tx/"key.pem")
    for version in ("baseline", "candidate"):
        (tx/(version+".elf")).write_text(sha(work/(version+"-extracted")/"sbin/usteerd")+"\n")
    (tx/"SHA256SUMS").write_text("".join(sha(tx/n)+"  "+n+"\n" for n in
        ("baseline.apk","candidate.apk","key.pem","baseline.elf","candidate.elf")))
    (tx/"manifest.digest").write_text(sha(tx/"SHA256SUMS")+"\n")
    (tx/"enabled").write_text("1\n")
    call(root, tx, "prepare")
    return root, tx

def call(root, tx, action, fault="none", code=0):
    p = subprocess.run(["sh", str(repo/"ci/w6x-deployment/shell-fixture.sh"),
        str(root), str(tx), str(apk), action, fault], capture_output=True, text=True, timeout=60)
    print(action, fault, p.returncode, p.stdout, p.stderr, flush=True)
    assert p.returncode == code, (action, fault, p.returncode, p.stdout, p.stderr)

def state(tx):
    return (tx/"state").read_text().strip()

def check(root, tx, version):
    wanted = "before" if version == "baseline" else "after"
    assert packages(root) == (tx/wanted).read_text().splitlines()
    assert sha(root/"sbin/usteerd") == (tx/(version+".elf")).read_text().strip()
    assert (root/"etc/config/usteer").read_bytes() == (tx/"config").read_bytes()
    assert not (root/"etc/config/usteer.apk-new").exists()
    if version == "baseline":
        assert (root/"etc/apk/world").read_bytes() == (tx/"world").read_bytes()
        assert (root/"etc/init.d/usteer").read_bytes() == (tx/"init").read_bytes()
        # The signed rollback should still satisfy the original unsigned APK pin.
        simulation = run(root, "--force-non-repository", "add", "--simulate",
            "--no-scripts", "--no-commit-hooks", tx/"baseline.apk")
        assert "(1/" not in simulation, simulation

def passed(case):
    results.append({"case":case,"passed":True})
    (out/"shell-results.json").write_text(json.dumps(results,indent=2)+"\n")
    print("PASS:",case,flush=True)

for fault in ("before_apk","after_apk","after_config"):
    r,t=setup(fault)
    call(r,t,"install",fault,-9)
    assert state(t)=="INSTALLING"
    call(r,t,"recover")
    assert state(t)=="ROLLED_BACK"
    check(r,t,"baseline")
    call(r,t,"recover")
    passed("SIGKILL_"+fault)

r,t=setup("waiting")
call(r,t,"install")
assert state(t)=="WAIT_CONFIRM"
check(r,t,"candidate")
call(r,t,"recover")
check(r,t,"baseline")
passed("unconfirmed recovery")

r,t=setup("confirmed")
call(r,t,"install"); call(r,t,"confirm")
assert state(t)=="CONFIRMED"
call(r,t,"recover")
assert state(t)=="CONFIRMED"
check(r,t,"candidate")
call(r,t,"rollback")
check(r,t,"baseline")
passed("confirmed preserved and manual rollback")

r,t=setup("rollback-crash")
call(r,t,"install")
call(r,t,"recover","after_downgrade",-9)
assert state(t)=="ROLLING_BACK"
call(r,t,"recover")
check(r,t,"baseline")
passed("SIGKILL after downgrade; recovery resumed")

r,t=setup("drift")
call(r,t,"install")
run(r,"del","--no-scripts","--no-commit-hooks","luci-app-usteer")
before=packages(r)
call(r,t,"recover",code=1)
assert state(t)=="RECOVERY_FAILED" and packages(r)==before
passed("unrelated package drift refused")

r,t=setup("post-confirm-edit")
call(r,t,"install"); call(r,t,"confirm")
p=r/"etc/config/usteer"
p.write_text(p.read_text()+"\toption debug_level '1'\n")
content=p.read_bytes()
for _ in range(2):
    call(r,t,"rollback",code=1)
    assert state(t)=="CONFIRMED" and p.read_bytes()==content and new in packages(r)
passed("post-confirm edits refused on repeated rollback")

r,t=setup("bad-backup")
(t/"config").write_text("changed")
call(r,t,"install",code=1)
assert state(t)=="PREPARED" and old in packages(r)
passed("modified backup refused before update")

r,t=setup("health")
call(r,t,"install","health",1)
assert state(t)=="INSTALLING"
call(r,t,"recover")
check(r,t,"baseline")
passed("health failure recoverable")
print("PASS: shared shell engine with real apk and actual process termination")
