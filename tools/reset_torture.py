#!/usr/bin/env python3
"""Reset the Sticky at random moments and check that durable state survives.

Runs against the storage stress build (firmware built with -DPIP_STORAGE_STRESS=1),
which saves pet.json continuously and logs every confirmed save. Each cycle
resets the board through the USB bridge's RTS line (EN reset; the flash chip
stays powered, so this is not a power-cut test), waits a random time, and
records the serial output. The analysis then checks every boot:

  * a valid copy was loaded (never "starting fresh" after the first boot);
  * its seq is at least the last save the previous boot confirmed;
  * its seq is at most one more (the save that was in flight).

Usage:
  reset_torture.py run PORT CYCLES LOG [--min 0.3] [--max 3.0] [--seed N]
  reset_torture.py analyze LOG
Needs pyserial for `run` (the ESP-IDF Python environment has it).
"""
import argparse
import random
import re
import sys
import time

BOOT_RE = re.compile(r"rst:0x[0-9a-f]+ \(")
LOADED_RE = re.compile(r"loaded pet from (\S+): seq=(\d+) boots=(\d+) tickles=(\d+)")
FRESH_RE = re.compile(r"no valid saved pet")
SAVED_RE = re.compile(r"saved pet seq=(\d+) \((\w+)\) in (\d+) ms: ESP_OK$")


def run(port, cycles, log_path, min_s, max_s, seed):
    import serial

    rng = random.Random(seed)
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = 115200
    ser.timeout = 0.05
    ser.dtr = False
    ser.rts = False
    ser.open()
    start = time.monotonic()
    buf = b""
    with open(log_path, "w", encoding="utf-8", errors="replace") as out:
        out.write(f"# reset torture on {port}: {cycles} cycles, {min_s}-{max_s} s, seed {seed}\n")
        for cycle in range(cycles):
            ser.rts = True  # EN low: reset
            time.sleep(0.1)
            ser.rts = False
            out.write(f"{time.monotonic() - start:9.3f} # host reset {cycle + 1}\n")
            deadline = time.monotonic() + rng.uniform(min_s, max_s)
            while time.monotonic() < deadline:
                buf += ser.read(4096)
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    out.write(f"{time.monotonic() - start:9.3f} {line.decode('utf-8', 'replace').rstrip()}\n")
            out.flush()
            if buf:  # a line cut off by the reset; keep it marked as partial
                out.write(f"{time.monotonic() - start:9.3f} [partial] {buf.decode('utf-8', 'replace').rstrip()}\n")
                buf = b""
        # Let the last boot run long enough to load and report.
        deadline = time.monotonic() + 3.0
        while time.monotonic() < deadline:
            buf += ser.read(4096)
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                out.write(f"{time.monotonic() - start:9.3f} {line.decode('utf-8', 'replace').rstrip()}\n")
    ser.close()
    print(f"wrote {log_path}")


def analyze(log_path):
    boots = []
    current = None
    with open(log_path, encoding="utf-8", errors="replace") as log:
        for raw in log:
            line = raw.rstrip("\n")
            if "[partial]" in line:
                continue
            if BOOT_RE.search(line):
                current = {"loaded": None, "source": None, "fresh": False, "saves": []}
                boots.append(current)
                continue
            if current is None:
                continue
            if m := LOADED_RE.search(line):
                current["loaded"], current["source"] = int(m.group(2)), m.group(1)
            elif FRESH_RE.search(line):
                current["fresh"] = True
            elif m := SAVED_RE.search(line):
                current["saves"].append((int(m.group(1)), int(m.group(3))))

    failures = []
    sources = {}
    in_flight_landed = 0
    checked = 0
    save_ms = []
    for i, boot in enumerate(boots):
        save_ms += [ms for _, ms in boot["saves"]]
        if i == 0:
            continue
        previous = boots[i - 1]
        confirmed = max((seq for seq, _ in previous["saves"]), default=previous["loaded"])
        if boot["fresh"]:
            failures.append(f"boot {i}: started fresh (lost state)")
            continue
        if boot["loaded"] is None:
            continue  # reset again before it logged the load; nothing to check
        checked += 1
        sources[boot["source"]] = sources.get(boot["source"], 0) + 1
        if confirmed is not None:
            if boot["loaded"] < confirmed:
                failures.append(f"boot {i}: loaded seq {boot['loaded']} < confirmed {confirmed} (rolled back)")
            elif boot["loaded"] > confirmed + 1:
                failures.append(f"boot {i}: loaded seq {boot['loaded']} > confirmed {confirmed} + 1")
            elif boot["loaded"] == confirmed + 1:
                in_flight_landed += 1

    print(f"boots seen: {len(boots)}, boots checked: {checked}")
    print(f"copy used on load: {sources}")
    print(f"in-flight save survived the reset: {in_flight_landed}")
    if save_ms:
        save_ms.sort()
        print(f"confirmed saves: {len(save_ms)}, time median {save_ms[len(save_ms) // 2]} ms, max {save_ms[-1]} ms")
    if failures:
        print("FAILURES:")
        for failure in failures:
            print("  " + failure)
        return 1
    print("PASS: every boot loaded a valid copy no older than the last confirmed save")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    run_p = sub.add_parser("run")
    run_p.add_argument("port")
    run_p.add_argument("cycles", type=int)
    run_p.add_argument("log")
    run_p.add_argument("--min", type=float, default=0.3)
    run_p.add_argument("--max", type=float, default=3.0)
    run_p.add_argument("--seed", type=int, default=1)
    an_p = sub.add_parser("analyze")
    an_p.add_argument("log")
    args = parser.parse_args()
    if args.command == "run":
        run(args.port, args.cycles, args.log, args.min, args.max, args.seed)
        return 0
    return analyze(args.log)


if __name__ == "__main__":
    sys.exit(main())
