#!/usr/bin/env python3
"""CI LAB ONLY. Separate-process journal watchdog; does NOT execute rollback."""
import argparse
import fcntl
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import secrets
import stat
import sys
import time

STATES = ("armed", "confirmed", "rollback_required")
SCHEMA = 2  # authenticated lab-only journal: older unsealed journals fail closed
CODES = {"armed": 10, "confirmed": 0, "rollback_required": 20}


class Refuse(Exception):
    pass


def need(condition, message):
    if not condition:
        raise Refuse(message)


def lab_dir(raw):
    path = Path(raw).absolute()
    need(path != Path("/tmp") and Path("/tmp") in path.parents,
         "journal outside disposable /tmp area")
    need(path.is_dir() and not path.is_symlink() and path.resolve() == path,
         "invalid or symlinked journal directory")
    need(stat.S_IMODE(path.stat().st_mode) & 0o077 == 0,
         "journal directory permissions are too permissive")
    return path


def token_hash(raw):
    path = Path(raw)
    need(path.is_file() and not path.is_symlink(), "token file unavailable")
    need(stat.S_IMODE(path.stat().st_mode) & 0o077 == 0,
         "token permissions are too permissive")
    secret = path.read_bytes()
    need(16 <= len(secret) <= 4096, "token size out of bounds")
    return hashlib.sha256(secret).hexdigest()


def seal_key(path):
    """Key outside journal directory, private. Same-user compromise is out of scope."""
    p = Path(path)
    need(p.is_file() and not p.is_symlink() and
         stat.S_IMODE(p.stat().st_mode) & 0o077 == 0,
         "missing, symlinked or public seal key")
    raw = p.read_bytes()
    need(32 <= len(raw) <= 4096, "seal key must have at least 32 bytes")
    return raw


def signed(record, key):
    body = {k: v for k, v in record.items() if k != "mac"}
    payload = json.dumps(body, sort_keys=True, separators=(",", ":")).encode()
    result = dict(body)
    result["mac"] = hmac.new(key, payload, hashlib.sha256).hexdigest()
    return result


def boot():
    return Path("/proc/sys/kernel/random/boot_id").read_text("ascii").strip()


def clock():
    return time.clock_gettime_ns(time.CLOCK_BOOTTIME)


def save(path, obj):
    raw = (json.dumps(obj, sort_keys=True, separators=(",", ":")) + "\n").encode()
    temp = path.parent / (".tmp-" + secrets.token_hex(12))
    fd = os.open(temp, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(raw)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp, path)
        dirfd = os.open(path.parent, os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(dirfd)
        finally:
            os.close(dirfd)
    finally:
        if temp.exists():
            temp.unlink()


def load(path, key):
    need(path.is_file() and not path.is_symlink() and path.stat().st_size <= 4096,
         "missing, oversized or symlinked journal")
    d = json.loads(path.read_text("utf-8"))
    need(type(d) is dict and set(d) == {
        "schema", "state", "boot", "armed_ns", "deadline_ns", "token_sha256", "mac"},
        "wrong journal structure")
    need(type(d["schema"]) is int and d["schema"] == SCHEMA,
         "unsupported schema")
    need(type(d["state"]) is str and d["state"] in STATES,
         "invalid state")
    need(type(d["boot"]) is str and re.fullmatch(r"[a-f0-9-]{36}", d["boot"]),
         "invalid boot identity")
    armed, deadline = d["armed_ns"], d["deadline_ns"]
    need(type(armed) is int and type(deadline) is int and
         0 <= armed < deadline <= armed + 60_000_000_000,
         "invalid deadline")
    need(type(d["token_sha256"]) is str and
         re.fullmatch(r"[a-f0-9]{64}", d["token_sha256"]),
         "invalid token commitment")
    need(type(d["mac"]) is str and re.fullmatch(r"[0-9a-f]{64}", d["mac"]),
         "invalid journal MAC")
    expected = signed(d, key)["mac"]
    need(hmac.compare_digest(d["mac"], expected), "journal MAC mismatch")
    return d


def one_turn(path, args):
    lockpath = path / ".lock"
    need(not lockpath.is_symlink(), "symlinked lock")
    fd = os.open(lockpath, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        journal = path / "journal.json"
        need(not journal.is_symlink(), "symlinked journal")
        key = seal_key(args.seal_key_file)
        if args.action == "arm":
            need(not journal.exists(), "journal cannot be rearmed")
            need(50 <= args.timeout_ms <= 60000, "invalid lab timeout")
            now = clock()
            record = {
                "schema": SCHEMA, "state": "armed", "boot": boot(),
                "armed_ns": now,
                "deadline_ns": now + args.timeout_ms * 1_000_000,
                "token_sha256": token_hash(args.token_file),
            }
            save(journal, signed(record, key))
            print("LAB supervisor armed: authenticated fsynced journal")
            return 10
        record = load(journal, key)
        state = record["state"]
        if state == "armed" and (
            record["boot"] != boot() or clock() >= record["deadline_ns"]
        ):
            state = "rollback_required"
            record["state"] = state
            save(journal, signed(record, key))
        if args.action == "confirm" and state != "rollback_required":
            need(secrets.compare_digest(token_hash(args.token_file),
                                        record["token_sha256"]),
                 "confirmation token mismatch")
            if state == "armed":
                state = "confirmed"
                record["state"] = state
                save(journal, signed(record, key))
        print("LAB supervisor state=" + state)
        return CODES[state]
    finally:
        os.close(fd)


def main():
    p = argparse.ArgumentParser(description="Lab-only independent decision watchdog")
    cmds = p.add_subparsers(dest="action", required=True)
    for name in ("arm", "check", "confirm", "watch"):
        sub = cmds.add_parser(name)
        sub.add_argument("journal_dir")
        sub.add_argument("--seal-key-file", required=True)
        if name in ("arm", "confirm"):
            sub.add_argument("--token-file", required=True)
        if name == "arm":
            sub.add_argument("--timeout-ms", type=int, required=True)
        if name == "watch":
            sub.add_argument("--poll-ms", type=int, default=20)
    args = p.parse_args()
    folder = lab_dir(args.journal_dir)
    if args.action == "watch":
        need(10 <= args.poll_ms <= 1000, "poll interval out of bounds")
        while True:
            code = one_turn(folder, args)
            if code != 10:
                return code
            time.sleep(args.poll_ms / 1000)
    return one_turn(folder, args)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (Refuse, OSError, UnicodeError, ValueError, TypeError) as error:
        print("FAIL CLOSED: " + str(error), file=sys.stderr)
        sys.exit(21)
