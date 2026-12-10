#!/usr/bin/env python3
"""Offline ARM64 OpenWrt QEMU guest runner; no NIC, no hardware access.

Based on serial command/phase mechanics independently accepted for r23/r24.
QEMU guest is disposable. Every guest command has an explicit result marker.
"""
import argparse
from pathlib import Path
import re
import socket
import subprocess
import time

def execute(image: Path, payload: Path, kernel: Path, log_path: Path):
    serial_path = log_path.parent / "a6-serial.sock"
    if serial_path.exists():
        serial_path.unlink()
    qemu = [
        "qemu-system-aarch64", "-machine", "virt", "-cpu", "cortex-a53",
        "-smp", "1", "-m", "512", "-nodefaults", "-display", "none",
        "-monitor", "none", "-nic", "none", "-serial",
        f"unix:{serial_path},server=on,wait=off",
        "-kernel", str(kernel), "-append",
        "root=/dev/vdb rw rootwait console=ttyAMA0",
        "-drive", f"if=none,id=root,file={image},format=qcow2",
        "-device", "virtio-blk-device,drive=root",
        "-drive", f"if=none,id=payload,file={payload},format=raw,readonly=on",
        "-device", "virtio-blk-device,drive=payload",
    ]
    with log_path.open("wb", buffering=0) as log:
        log.write(("QEMU_ARGV " + repr(qemu) + "\n").encode())
        process = subprocess.Popen(qemu, stdout=log, stderr=log)
        try:
            for _ in range(150):
                if serial_path.exists():
                    break
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU died before serial socket rc={process.returncode}")
                time.sleep(0.2)
            else:
                raise TimeoutError("QEMU serial listener")
            with socket.socket(socket.AF_UNIX) as serial:
                for _ in range(100):
                    try:
                        serial.connect(str(serial_path))
                        break
                    except (FileNotFoundError, ConnectionRefusedError):
                        if process.poll() is not None:
                            raise RuntimeError("QEMU exited before serial connect")
                        time.sleep(0.2)
                else:
                    raise TimeoutError("Connect QEMU serial socket")
                serial.settimeout(1.0)

                def send(line):
                    serial.sendall((line + "\n").encode())

                def wait_for(pattern, timeout, tick=None):
                    deadline = time.monotonic() + timeout
                    data = bytearray()
                    pattern = re.compile(pattern)
                    while time.monotonic() < deadline:
                        try:
                            chunk = serial.recv(65536)
                        except socket.timeout:
                            if tick:
                                tick()
                            if process.poll() is not None:
                                raise RuntimeError(f"QEMU exited rc={process.returncode}; expected {pattern.pattern!r}")
                            continue
                        if not chunk:
                            raise RuntimeError(f"Closed serial; expected {pattern.pattern!r}")
                        log.write(chunk)
                        data.extend(chunk)
                        if len(data) > 4_000_000:
                            del data[:-2_000_000]
                        match = pattern.search(data)
                        if match:
                            return match
                    raise TimeoutError(f"Guest serial marker missing: {pattern.pattern!r}")

                def boot():
                    wait_for(rb"root@[^\r\n]+[:][^\r\n]*# ", 260, lambda: send(""))
                    send("mkdir -p /mnt/lab; mount -o ro /dev/vda /mnt/lab 2>/dev/null; test -f /mnt/lab/guest.sh && printf 'PAYLOAD_READY\\n'")
                    wait_for(rb"PAYLOAD_READY\r?\n", 80)

                boot()
                phases = ["claim_matrix", "seed", "configure", "reboot", "baseline", "arm_timeout", "upgrade_recovery", "candidate_recovery", "wait_timeout", "arm_boot", "upgrade_recovery", "candidate_recovery", "reboot", "wait_boot", "arm_missing", "wait_missing", "arm_fault", "upgrade_recovery", "candidate_recovery", "fault_missing", "verify_fault_missing", "verify_fault_corrupt", "wait_timeout", "arm_claimed", "upgrade_recovery", "candidate_recovery", "pause_claimed", "reboot", "resume_claimed", "arm_apk_done", "upgrade_recovery", "candidate_recovery", "pause_apk_done", "reboot", "resume_apk_done", "arm_claimed", "upgrade_recovery", "candidate_recovery", "pause_claimed", "fixture_inflight", "reboot", "verify_inflight_refusal", "resume_claimed", "arm_confirm", "upgrade_recovery", "candidate_recovery", "confirm_early", "confirmed_timeout", "reboot", "confirmed_boot"]
                for i, phase in enumerate(phases):
                    log.write(f"\nHOST_PHASE_BEGIN {i} {phase}\n".encode())
                    if phase == "reboot":
                        send("reboot")
                        wait_for(rb"Restarting system|reboot: Restarting", 90)
                        boot()
                        continue
                    send(f"sh /mnt/lab/guest.sh {phase}; printf '\\nAUDIT_{i}_%s\\n' $?")
                    status = wait_for(fr"AUDIT_{i}_(\d+)\r?\n".encode(), 540)
                    if status.group(1) != b"0":
                        raise RuntimeError(f"Guest phase {phase} rc={status.group(1).decode()}")
                log.write(b"HOST_RESULT INTEGRATED_DEPLOY_ALL_PHASES_PASS\n")
                send("poweroff")
        finally:
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.terminate()
                try:
                    process.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            serial_path.unlink(missing_ok=True)

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("image", type=Path)
    ap.add_argument("payload", type=Path)
    ap.add_argument("kernel", type=Path)
    ap.add_argument("log", type=Path)
    args = ap.parse_args()
    execute(args.image.resolve(), args.payload.resolve(), args.kernel.resolve(), args.log.resolve())
