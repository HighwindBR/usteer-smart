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

def execute(image: Path, payload: Path, kernel: Path, log_path: Path, interface=False):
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
                phases = ["seed","configure","reboot","baseline","stage_claimed","arm","apply","reboot","wait_claimed","reboot","resume_claimed","stage_apk_done","arm","apply","reboot","wait_apk_done","reboot","resume_apk_done","stage_uncertain","arm","mark_uncertain","reboot","uncertain_boot"]
                if interface:
                    phases = ["seed", "configure", "reboot", "baseline", "cli:check",
                              "cli:status", "cli:stage", "cli:status",
                              "reject:apply", "reject:apply wrong", "reject:apply --approve-lab-apply extra",
                              "cli:apply --approve-lab-apply",
                              "cli:status", "reject:confirm", "reject:confirm wrong",
                              "reject:confirm --approve-lab-confirm extra", "reboot",
                              "cli:recover --verify-lab-recovery", "cli:check", "cli:stage",
                              "cli:apply --approve-lab-apply", "cli:confirm --approve-lab-confirm",
                              "cli:status", "reboot", "confirmed_boot"]
                for i, phase in enumerate(phases):
                    log.write(f"\nHOST_PHASE_BEGIN {i} {phase}\n".encode())
                    if phase == "reboot":
                        send("reboot")
                        wait_for(rb"Restarting system|reboot: Restarting", 90)
                        boot()
                        continue
                    command = f"sh /mnt/lab/guest.sh {phase}"
                    if phase.startswith("cli:"):
                        command = f"sh /mnt/lab/target-interface.sh {phase[4:]}"
                    elif phase.startswith("reject:"):
                        args = phase[7:]
                        verb = args.split()[0]
                        state = "STAGED" if verb == "apply" else "CANDIDATE_READY"
                        verifier = "target_verify_baseline" if verb == "apply" else "target_verify_candidate"
                        # Verify refusal code, unchanged journal, expected state and actual package/service health.
                        command = (
                            "(set -eu; d=/root/r24-native-installer-lab/active; "
                            "before=$(cat \"$d/journal\"); "
                            f"case \"$before\" in '{state} '*) ;; *) exit 1;; esac; "
                            "rc=0; "
                            f"sh /mnt/lab/target-interface.sh {args} || rc=$?; "
                            "test \"$rc\" -eq 3; test \"$(cat \"$d/journal\")\" = \"$before\"; "
                            ". /mnt/lab/target-stage.sh; "
                            f"{verifier} \"$d\"; "
                            "test \"$(cat \"$d/journal\")\" = \"$before\"; "
                            f"printf 'PASS LAB_APPROVAL_REFUSAL_UNCHANGED {args}\\n')"
                        )
                    send(f"{command}; printf '\\nAUDIT_{i}_%s\\n' $?")
                    status = wait_for(fr"AUDIT_{i}_(\d+)\r?\n".encode(), 540)
                    if status.group(1) != b"0":
                        raise RuntimeError(f"Guest phase {phase} rc={status.group(1).decode()}")
                log.write(b"HOST_RESULT INSTALLER_NATIVE_ALL_PHASES_PASS\n")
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
    ap.add_argument("--interface", action="store_true")
    args = ap.parse_args()
    execute(args.image.resolve(), args.payload.resolve(), args.kernel.resolve(), args.log.resolve(), args.interface)
