#!/usr/bin/env python3
"""Standalone CI LAB recovery executor. NEVER for a router or host filesystem.

Restricts execution to a private /tmp/tmp.* scratch root as non-root user.
Genuine candidate APK, but old APK and dependencies are synthetic.
No network, package scripts, commit hooks, SSH, UCI or wireless operations.
"""
import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import re
import signal
import shutil
import stat
import subprocess
import sys
import time

OLD = "usteer-2025.10.04~1d6524c6-r1"
NEW = "usteer-ng-0.2.0-r22"
OTHER = frozenset(["w6x-test-keeper-1-r1"] +
    [p + "-1-r1" for p in ("libblobmsg-json20260213", "libc", "libjson-c5",
                         "libnl-tiny1", "libubox20260213", "libubus20251202")])


class Reject(Exception):
    pass


def need(ok, reason):
    if not ok:
        raise Reject(reason)


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for part in iter(lambda: f.read(1048576), b""):
            h.update(part)
    return h.hexdigest()


def safe(path, directory=False):
    p = Path(path)
    need(p.is_absolute() and not p.is_symlink() and p.exists() and
         p.resolve() == p, "untrusted path: " + str(p))
    need(p.is_dir() if directory else p.is_file(), "wrong path type: " + str(p))
    return p


def exec_cmd(args, desc):
    r = subprocess.run(args, text=True, capture_output=True, timeout=12)
    need(r.returncode == 0, desc + ": rc=" + str(r.returncode) +
         " " + r.stderr[-400:])
    return r.stdout


class Recovery:
    def __init__(self, a):
        need(os.geteuid() != 0, "forbidden for root / physical router")
        self.work = safe(a.scratch, True)
        need(self.work.parent == Path("/tmp") and
             self.work.name.startswith("tmp.") and
             stat.S_IMODE(self.work.stat().st_mode) & 0o077 == 0,
             "not a private mktemp CI work directory")
        self.root = safe(str(self.work / "root"), True)
        self.journal = safe(a.journal, True)
        need(self.journal.parent == self.work, "foreign journal")
        self.baseline = safe(a.baseline)
        need(self.baseline.parent == self.work and
             self.baseline.name == OLD + ".apk", "foreign baseline")
        self.candidate = safe(a.candidate)
        need(self.candidate.name == NEW + ".apk", "unexpected candidate")
        self.apk_bin = safe(a.apk_bin)
        self.seal_key_file = safe(a.seal_key_file)
        need(self.seal_key_file.parent == self.work,
             "seal key outside scratch root")
        self.supervisor = safe(a.supervisor)
        need(self.supervisor.name == "rc2-lab-supervisor.py",
             "wrong supervisor")
        self.backup = {x: self.work / (x + ".backup")
                       for x in ("config", "init", "world", "binary")}
        self.expected = {x: getattr(a, "sha_" + x) for x in
                         ("old", "new", "config", "init", "world", "binary")}
        need(all(re.fullmatch(r"[0-9a-f]{64}", s) for s in self.expected.values()),
             "missing or malformed independently supplied SHA-256")
        self.apk_args = [str(self.apk_bin), "--root", str(self.root),
                         "--arch", "aarch64_cortex-a53",
                         "--repositories-file", "/dev/null", "--no-network",
                         "--no-cache", "--allow-untrusted",
                         "--force-non-repository"]
        self.verify_inputs()

    def verify_inputs(self):
        need(sha(self.baseline) == self.expected["old"],
             "synthetic baseline APK hash mismatch")
        need(sha(self.candidate) == self.expected["new"],
             "candidate APK hash mismatch")
        for key, path in self.backup.items():
            need(path.is_file() and not path.is_symlink() and
                 sha(path) == self.expected[key],
                 "missing, symlinked or modified backup: " + key)

    def installed(self):
        data = exec_cmd(self.apk_args + ["info", "-v"], "apk inventory")
        parts = [line.split()[0] for line in data.splitlines() if line.strip()]
        need(len(parts) == len(set(parts)), "duplicate package inventory")
        names = frozenset(parts)
        need(names in (OTHER, OTHER | {OLD}, OTHER | {NEW}),
             "unrecognized APK package inventory")
        keeper = self.root / "etc/w6x-keeper"
        need(keeper.is_file() and not keeper.is_symlink() and
             keeper.read_bytes() == b"unrelated-package-survives\n",
             "keeper missing or modified")
        return names

    def transaction(self, verb, *args):
        exec_cmd(self.apk_args + [verb, "--no-scripts", "--no-commit-hooks",
                                  *args], "scratch apk " + verb)

    @staticmethod
    def fault_at(checkpoint):
        # Deliberate CI-only SIGKILL, under non-root private /tmp guard.
        # It runs AFTER a successful, completed APK transaction, never mid-DB write.
        if os.environ.get("W6X_RC216_FAULT") == checkpoint:
            os.kill(os.getpid(), signal.SIGKILL)

    def recover(self):
        self.verify_inputs()  # fail before a package mutation
        state = self.installed()
        if NEW in state:
            self.transaction("del", "usteer-ng")
            self.fault_at("after_remove_candidate")
            need(self.installed() == OTHER, "unexpected state after remove")
        if OLD not in self.installed():
            self.transaction("add", str(self.baseline))
            self.fault_at("after_restore_baseline")
        need(self.installed() == OTHER | {OLD}, "baseline not restored")
        dst = {"config": self.root / "etc/config/usteer",
               "init": self.root / "etc/init.d/usteer",
               "world": self.root / "etc/apk/world"}
        for key, path in dst.items():
            need(path.parent.is_dir() and not path.is_symlink() and
                 path.resolve().is_relative_to(self.root),
                 "unsafe destination: " + key)
            shutil.copyfile(self.backup[key], path)
        need(sha(self.root / "sbin/usteerd") == self.expected["binary"],
             "synthetic restored binary mismatch")
        for key, path in dst.items():
            need(sha(path) == self.expected[key], "restore mismatch: " + key)
        need(self.installed() == OTHER | {OLD}, "final package drift")
        print("PASS: independent lab actor restored the synthetic old APK",
              flush=True)

    def run(self, max_seconds, poll_ms):
        deadline = time.monotonic() + max_seconds
        while time.monotonic() < deadline:
            r = subprocess.run([sys.executable, str(self.supervisor), "check",
                                str(self.journal), "--seal-key-file",
                                str(self.seal_key_file)], capture_output=True,
                               text=True, timeout=5)
            if r.returncode == 10:
                time.sleep(poll_ms / 1000)
            elif r.returncode == 0:
                print("PASS: confirmed journal; independent actor left APK unchanged",
                      flush=True)
                return
            elif r.returncode == 20:
                self.recover()
                return
            else:
                raise Reject("journal refused: " + r.stderr[-300:])
        raise Reject("supervisor did not reach a valid decision")


def main():
    p = argparse.ArgumentParser(description="CI sandbox-only recovery actor")
    for name in ("scratch", "apk-bin", "baseline", "candidate", "journal",
                 "supervisor", "seal-key-file", "sha-old", "sha-new", "sha-config", "sha-init",
                 "sha-world", "sha-binary"):
        p.add_argument("--" + name, required=True)
    p.add_argument("--poll-ms", type=int, default=20)
    p.add_argument("--max-seconds", type=float, default=5)
    a = p.parse_args()
    need(0 < a.max_seconds <= 15 and 10 <= a.poll_ms <= 1000,
         "invalid lab watchdog limits")
    recovery = Recovery(a)
    lockfile = recovery.work / ".rc215-actor.lock"
    need(not lockfile.is_symlink(), "symlinked actor lock")
    fd = os.open(lockfile, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        recovery.run(a.max_seconds, a.poll_ms)
    finally:
        os.close(fd)


if __name__ == "__main__":
    try:
        main()
    except (Reject, OSError, ValueError, BlockingIOError,
            subprocess.TimeoutExpired) as error:
        print("FAIL CLOSED: " + str(error), file=sys.stderr)
        sys.exit(21)
