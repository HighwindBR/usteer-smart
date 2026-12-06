"""Test shared controller using a deterministic shell fixture, real flock and SIGKILL."""
import json
import pathlib
import subprocess
import sys
import time
import os

work, out = map(pathlib.Path, sys.argv[1:3])
repo = pathlib.Path(__file__).resolve().parents[2]
fixture = repo/"ci/w6x-deployment/controller-fixture.sh"
results = []
def setup(name):
    t = work/("controller-"+name)
    t.mkdir()
    (t/"state").write_text("PREPARED\n")
    return t
def call(t, cmd, boot="boot1", code=0):
    p = subprocess.run(["sh",str(fixture),str(t),cmd,boot],capture_output=True,text=True,timeout=15)
    print(cmd,p.returncode,p.stdout,p.stderr,flush=True)
    assert p.returncode==code
def phase(t):
    return (t/"state").read_text().strip()
def wait(t, predicate):
    until=time.monotonic()+8
    while time.monotonic()<until:
        if predicate(): return
        time.sleep(.05)
    raise AssertionError((t,phase(t)))
def start(t):
    call(t,"queue")
    return subprocess.Popen(["sh",str(fixture),str(t),"tick","boot1"])
def finish(p):
    assert p.wait(timeout=12)==0
def passed(name):
    results.append({"case":name,"passed":True})
    (out/"controller-results.json").write_text(json.dumps(results,indent=2)+"\n")
    print("PASS:",name,flush=True)
for mode in ("confirm","timeout","rollback","orphan"):
    t=setup(mode); p=start(t)
    wait(t,lambda:phase(t)=="WAIT_CONFIRM" and (t/"deadline.boot").exists())
    call(t,"queue",code=1)
    if mode=="confirm":
        call(t,"confirm"); finish(p); assert phase(t)=="CONFIRMED"
    elif mode=="rollback":
        call(t,"rollback"); finish(p); assert phase(t)=="ROLLED_BACK"
    elif mode=="timeout":
        finish(p); assert phase(t)=="ROLLED_BACK"
    else:
        p.kill(); p.wait()
        # sleep can retain the lock until it exits; retry via next monitor tick.
        time.sleep(1.2); call(t,"tick"); assert phase(t)=="ROLLED_BACK"
    passed(mode)
t=setup("stale")
call(t,"queue"); call(t,"tick","boot2")
assert phase(t)=="PREPARED" and not (t/"request-install").exists()
passed("stale install request ignored after reboot")
t=setup("boot-recovery")
(t/"state").write_text("INSTALLING\n")
call(t,"tick","boot2"); assert phase(t)=="ROLLED_BACK"
passed("boot monitor recovers incomplete installation")
t=setup("confirmed")
(t/"state").write_text("CONFIRMED\n")
call(t,"tick","boot2"); assert phase(t)=="CONFIRMED"
call(t,"rollback"); assert phase(t)=="ROLLED_BACK"
passed("confirmed survives boot and allows manual rollback")
print("PASS: shared controller lock, watchdog, requests and boot-state tests")
