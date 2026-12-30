#!/usr/bin/env python3
"""Interactive integration test for init, wait ownership, and orphan adoption."""
import os
import select
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run_case(label, emulator, cfg, bits, cores, rounds):
    disk = ROOT / f"build/maynix{bits}.img"
    stage = ROOT / f"build/stage1_{bits}.bin"
    cmd = [str(ROOT.parent / "build" / emulator), "--cfg", str(cfg),
           "--max-cycles", "10000000000", "-B", str(disk), "-c", f"0:{stage}"]
    proc = subprocess.Popen(cmd, cwd=ROOT, stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            bufsize=0)
    out = bytearray()
    cursor = 0

    def expect(marker, timeout=60):
        nonlocal cursor
        needle = marker.encode()
        deadline = time.monotonic() + timeout
        found = out.find(needle, cursor)
        while found < 0:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise RuntimeError(f"{label}: timed out waiting for {marker!r}\n" + out.decode(errors="replace"))
            ready, _, _ = select.select([proc.stdout], [], [], remaining)
            if not ready:
                continue
            chunk = os.read(proc.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"{label}: emulator exited before {marker!r}\n" + out.decode(errors="replace"))
            out.extend(chunk)
            found = out.find(needle, cursor)
        cursor = found + len(needle)

    def send(line):
        proc.stdin.write((line + "\n").encode())
        proc.stdin.flush()

    try:
        expect("init-rc-once")
        expect("init: /etc/rc completed")
        expect("maynix:/#")
        for _ in range(rounds):
            send("proccheck")
            expect("non-child wait rejected")
            expect("maynix:/#")
            send("exit")
            expect("Welcome to MAYNIX")
            expect("maynix:/#")
        send("echo INIT-RESPAWN-OK")
        expect("INIT-RESPAWN-OK")
        expect("maynix:/#")
        send("halt")
        expect("MAYNIX halted.")
        proc.wait(timeout=5)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    count = out.decode(errors="replace").count("orphan child survived parent")
    if count != rounds:
        raise RuntimeError(f"{label}: expected {rounds} orphan completions, saw {count}\n" + out.decode(errors="replace"))
    if out.decode(errors="replace").count("init-rc-once") != 1:
        raise RuntimeError(f"{label}: /etc/rc did not run exactly once")
    print(f"{label}: passed ({rounds} orphan completions)")


if __name__ == "__main__":
    subprocess.run(["make", "build/maynix64.img", "build/maynix32.img"], cwd=ROOT, check=True)
    run_case("64-bit SMP", "mayn_soc_emu", ROOT / "emu64.conf", 64, 4, 6)
    run_case("32-bit SMP", "mayn32_soc_emu", ROOT / "emu32.conf", 32, 4, 1)
    one = ROOT / "build/emu32-1core.conf"
    one.write_text((ROOT / "emu32.conf").read_text().replace("N_CORES=4", "N_CORES=1"))
    run_case("32-bit single-core", "mayn32_soc_emu", one, 32, 1, 1)
