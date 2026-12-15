#!/usr/bin/env python3
"""Audit a serial log from the sleep/wake endurance build.

Firmware: idf.py -B build-cycle -DPIP_SLEEP_CYCLE_TEST=1 build, then app-flash.
Every boot draws its first frame, draws the sleep screen and deep-sleeps with
a 3 s timer wake. This checks every complete cycle in the log:

  * the boot came from deep sleep (rst:0x5) and reports a timer wake;
  * the first frame and the sleep screen were both drawn, and every full
    refresh took a real panel refresh (>= 1.5 s, not the ~0.27 s of a panel
    that silently ignored the frame);
  * Pip's boot count rose by exactly one;
  * no errors, panics, aborts or watchdog reports.

Usage: sleep_cycle_check.py LOG
"""
import re
import sys

RESET_RE = re.compile(r"rst:0x([0-9a-f]+) \((\w+)\)")
WAKE_RE = re.compile(r"pip: boot: (.+) wake")
BOOTS_RE = re.compile(r"SLEEP CYCLE TEST BUILD: boots=(\d+)")
FIRST_RE = re.compile(r"first frame complete (\d+) ms after boot")
FULL_RE = re.compile(r"display: mono_full: convert \d+ us, panel (\d+) ms")
SLEEP_RE = re.compile(r"deep sleep: wake on any button or in (\d+) s")
FAULT_RE = re.compile(r" E \(|Guru Meditation|abort\(\)|task_wdt|Backtrace|assert failed")


def main(path):
    boots = []
    current = None
    with open(path, encoding="utf-8", errors="replace") as log:
        for raw in log:
            line = raw.rstrip("\n")
            if m := RESET_RE.search(line):
                current = {"reset": m.group(2), "wake": None, "count": None, "first_ms": None,
                           "full_ms": [], "slept": False, "faults": []}
                boots.append(current)
                continue
            if current is None:
                continue
            if m := WAKE_RE.search(line):
                current["wake"] = m.group(1)
            elif m := BOOTS_RE.search(line):
                current["count"] = int(m.group(1))
            elif m := FIRST_RE.search(line):
                current["first_ms"] = int(m.group(1))
            elif m := FULL_RE.search(line):
                current["full_ms"].append(int(m.group(1)))
            elif SLEEP_RE.search(line):
                current["slept"] = True
            if FAULT_RE.search(line) and "esp_core_dump" not in line:
                current["faults"].append(line.strip())

    complete = [b for b in boots if b["slept"]]
    problems = []
    previous_count = None
    for i, boot in enumerate(complete):
        label = f"cycle {i + 1}"
        if i > 0 and (boot["reset"] != "DSLEEP" or boot["wake"] != "timer"):
            problems.append(f"{label}: reset {boot['reset']}, wake {boot['wake']} (expected DSLEEP / timer)")
        if boot["first_ms"] is None:
            problems.append(f"{label}: no first frame")
        if len(boot["full_ms"]) < 2:
            problems.append(f"{label}: {len(boot['full_ms'])} full refreshes (expected first frame + sleep screen)")
        for ms in boot["full_ms"]:
            if ms < 1500:
                problems.append(f"{label}: full refresh took only {ms} ms (panel ignored the frame?)")
        if boot["count"] is not None and previous_count is not None and boot["count"] != previous_count + 1:
            problems.append(f"{label}: boot count {boot['count']} after {previous_count}")
        previous_count = boot["count"] if boot["count"] is not None else previous_count
        problems += [f"{label}: {fault}" for fault in boot["faults"]]

    firsts = sorted(b["first_ms"] for b in complete[1:] if b["first_ms"] is not None)
    fulls = sorted(ms for b in complete for ms in b["full_ms"])
    print(f"boots in log: {len(boots)}, complete cycles: {len(complete)}")
    if firsts:
        print(f"wake to first frame: median {firsts[len(firsts) // 2]} ms, min {firsts[0]}, max {firsts[-1]}")
    if fulls:
        print(f"full refreshes: {len(fulls)}, panel median {fulls[len(fulls) // 2]} ms, min {fulls[0]}, max {fulls[-1]}")
    counts = [b["count"] for b in complete if b["count"] is not None]
    if counts:
        print(f"Pip's boot count: {counts[0]} -> {counts[-1]}")
    if problems:
        print(f"PROBLEMS ({len(problems)}):")
        for problem in problems[:40]:
            print("  " + problem)
        return 1
    print("PASS: every cycle woke from deep sleep on its timer, drew both frames, counted the boot, no faults")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1]))
