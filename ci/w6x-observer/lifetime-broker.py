#!/usr/bin/env python3
"""Run one native fixture against an explicitly private ubus socket."""
import os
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
