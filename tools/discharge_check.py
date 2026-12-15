#!/usr/bin/env python3
"""Check the flat-battery test's record: the power cut, and the gauge.

The flat-battery test build (firmware built with -DPIP_DISCHARGE_TEST=1)
saves pet.json continuously on battery until the battery is empty, appending
the fuel gauge's reading to discharge.txt in userdata every minute, and a
"boot" line at every boot (brown-out resets near the end included). On USB
it prints the file over serial as "DISCHARGE record: ..." lines. Give this
tool a serial log of a USB boot (tools/serial_log.py).

The power cut: for every boot after the first it checks that a valid copy of
pet.json was loaded, its boot save succeeded, the loaded seq is at least the
last save known to be confirmed before it (the previous boot's save, or the
seq in the last minute line that survived), the boot count went up, and the
notes and Journal counts didn't change (userdata wasn't formatted).

The gauge (spike F7's full-discharge check): for the longest run on battery,
how long it lasted, the charge drawn by integrating the average current, the
gauge's remaining capacity at the start and end, and the voltage at each
10% so the low-battery thresholds (pip/state/battery.h) can be checked.

Usage: discharge_check.py LOG
"""
import re
import sys

RECORD_RE = re.compile(r"DISCHARGE record: (.*)$")
FIELD_RE = re.compile(r"(\w+)=(-?\d+(?:\.\d+)?)")
RESETS = {0: "unknown", 1: "power-on", 2: "external", 3: "software", 4: "panic", 5: "interrupt watchdog",
          6: "task watchdog", 7: "watchdog", 8: "deep sleep", 9: "brown-out", 10: "SDIO", 11: "USB",
          12: "JTAG", 13: "eFuse", 14: "power glitch", 15: "CPU lock-up"}


def fields(text):
    return {k: float(v) if "." in v else int(v) for k, v in FIELD_RE.findall(text)}


def main(path):
    lines = []
    with open(path, encoding="utf-8", errors="replace") as log:
        for raw in log:
            if m := RECORD_RE.search(raw.rstrip("\n")):
                lines.append(m.group(1))
    if not lines:
        print("no 'DISCHARGE record:' lines in the log")
        return 1

    failures = []
    boots = []          # (index, fields)
    runs = []           # lists of minute readings, one per boot
    confirmed = None    # the newest seq known to have been saved
    resets = {}
    for i, text in enumerate(lines):
        if text.startswith("boot "):
            now = fields(text)
            reason = RESETS.get(now.get("reset", 0), str(now.get("reset")))
            resets[reason] = resets.get(reason, 0) + 1
            if boots:
                _, before = boots[-1]
                if now["copy"] < 0:
                    failures.append(f"line {i + 1}: no valid pet.json copy (started fresh)")
                if confirmed is not None and now["loaded"] < confirmed:
                    failures.append(f"line {i + 1}: loaded seq {now['loaded']} < confirmed {confirmed} (rolled back)")
                if now["boots"] <= before["boots"]:
                    failures.append(f"line {i + 1}: boots {now['boots']} after {before['boots']} (went back)")
                for key in ("notes", "journal"):
                    if now[key] != before[key]:
                        failures.append(f"line {i + 1}: {key} {before[key]} -> {now[key]} (userdata changed)")
            if not now["saved"]:
                failures.append(f"line {i + 1}: the boot save failed")
            boots.append((i, now))
            confirmed = now["boot_save"] if now["saved"] else confirmed
            runs.append([])
        elif text.startswith("t="):
            reading = fields(text)
            confirmed = max(confirmed or 0, reading["seq"])
            if runs:
                runs[-1].append(reading)

    print(f"record lines: {len(lines)}; boots: {len(boots)}; resets: {resets}")
    print(f"power cuts checked (boots after the first): {max(len(boots) - 1, 0)}")

    battery_runs = [r for r in runs if r and not r[0].get("usb")]
    if battery_runs:
        run = max(battery_runs, key=len)
        first, last = run[0], run[-1]
        hours = last["t"] / 3600
        drawn = sum(-r["ma10"] / 10 for r in run[1:]) * 60 / 3600  # mAh, a reading a minute
        print(f"longest run on battery: {len(run)} readings, {hours:.2f} h")
        print(f"  gauge: {first['pct']}% {first['mv']} mV -> {last['pct']}% {last['mv']} mV; "
              f"remaining {first['rem'] / 10:.1f} -> {last['rem'] / 10:.1f} mAh (0.1 mAh units)")
        print(f"  charge drawn by the average current: {drawn:.1f} mAh "
              f"(mean {drawn / hours if hours else 0:.1f} mA)")
        print("  voltage at each 10%:")
        seen = set()
        for r in run:
            if r["pct"] % 10 == 0 and r["pct"] not in seen:
                seen.add(r["pct"])
                left = (last["t"] - r["t"]) / 60
                print(f"    {r['pct']:3d}%  {r['mv']} mV, {left:.0f} min before the last reading")
        for mark in (15, 5, 0):
            hit = next((r for r in run if r["pct"] <= mark), None)
            if hit:
                print(f"  first at or below {mark}%: {hit['mv']} mV, "
                      f"{(last['t'] - hit['t']) / 60:.0f} min before the last reading")
        low_v = min(r["mv"] for r in run)
        print(f"  lowest voltage read: {low_v} mV")
    else:
        print("no minute readings on battery")

    if any(t.startswith("usb plugged in") for t in lines):
        print("note: USB was plugged in during a run, which stopped it")
    if failures:
        print("FAILURES:")
        for failure in failures:
            print("  " + failure)
        return 1
    print("PASS: after every reset Pip loaded a valid copy no older than its last confirmed save, "
          "and the rest of userdata was intact")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1]))
