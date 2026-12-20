#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""AERIAL probe's log: the readings the FM-1 sends over USB-MIDI (one SysEx frame a window, about 60 a second) into CSV
files, one per source (BT, WIFI, KEYS), with a line on the terminal twice a second. Ctrl-C ends it and prints, for
each source, every reading's mean per marker (REC on the FM-1 counts them up), so "hand off" (marker 0) and "hand on"
(marker 1) sit side by side.

    python tools/aerial_log.py                 the FM-1 found by its port name (AERIAL, FM-1)
    python tools/aerial_log.py --port NAME     another port
    python tools/aerial_log.py --list          the MIDI ports
    python tools/aerial_log.py --out DIR       where the CSV files go (default: logs/)
    python tools/aerial_log.py --seconds 30    stop by itself after 30 seconds

Needs mido and python-rtmidi (pip install mido python-rtmidi).

The frame (app/app.c send_frame): F0 7D 45 54 01, mode, tune + 1 (2 x 7 bits), marker (2 x 7), dt ms (2 x 7),
time ms (4 x 7), the count of readings, then each: flags (bit 0 a value, bit 1 moved) and the value (5 x 7 bits,
32-bit two's complement), F7."""
import argparse
import csv
import math
import sys
import time
from pathlib import Path

MODES = ["BT", "WIFI", "KEYS"]
NAMES = {   # as app/app.c CH_NAME
    "BT": ["RSSI0", "RSSI1", "RSSI2", "RSSI3", "RX GAIN", "ANL OUT", "AGC 80", "AGC 84", "AGC 88", "AGC 8C", "AGC 90",
           "AGC 94", "ADV/S", "ADV RSSI"],
    "WIFI": ["FRAMES/S", "RSSI A", "RSSI B", "RSSI C", "STRONGEST", "LOUDEST TX", "CRC ERR/S", "PHY ERR/S",
             "FALSE CCA/S", "PLCP ERR/S", "BUSY US/S", "IDLE US/S"],
    "KEYS": ["KEY", "KEY SPAN", "ALL KEYS", "ALL SPAN", "SAMPLES/S"],
}
KEY_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def get7(d, i, n):
    v = 0
    for k in range(n):
        v |= (d[i + k] & 0x7F) << (7 * k)
    return v


def decode(d):
    """a frame's data (between F0 and F7) -> dict, or None when it is not AERIAL's"""
    if len(d) < 17 or list(d[:4]) != [0x7D, 0x45, 0x54, 0x01]:
        return None
    mode = d[4]
    if mode >= len(MODES):
        return None
    f = {"mode": MODES[mode], "tune": get7(d, 5, 2) - 1, "marker": get7(d, 7, 2), "dt": get7(d, 9, 2),
         "t": get7(d, 11, 4)}
    n, i, vals = d[15], 16, []
    for _ in range(n):
        if i + 6 > len(d):
            return None
        flags, v = d[i], get7(d, i + 1, 5) & 0xFFFFFFFF
        vals.append((v - (1 << 32) if v >= 1 << 31 else v) if flags & 1 else None)
        i += 6
    f["vals"] = vals
    return f


def tune_text(mode, tune):
    if mode == "BT":
        return "37/38/39" if tune < 0 else f"{2402 + tune} MHz"
    if mode == "WIFI":
        return f"ch {tune}"
    note = 53 + tune
    return f"key {KEY_NAMES[note % 12]}{note // 12 - 1}"


def pick_port(names, want):
    if want:
        hits = [n for n in names if want.lower() in n.lower()]
    else:
        hits = [n for n in names if "aerial" in n.lower()] or [n for n in names if "fm-1" in n.lower()]
    return hits[0] if hits else None


class Stats:
    """per source, per marker, per reading: count, sum, sum of squares, min, max"""

    def __init__(self):
        self.s = {}

    def add(self, mode, marker, vals):
        seg = self.s.setdefault(mode, {}).setdefault(marker, [None] * len(vals))
        for k, v in enumerate(vals):
            if v is None:
                continue
            if seg[k] is None:
                seg[k] = [0, 0.0, 0.0, v, v]
            a = seg[k]
            a[0] += 1
            a[1] += v
            a[2] += v * v
            a[3] = min(a[3], v)
            a[4] = max(a[4], v)

    def report(self):
        for mode, segs in self.s.items():
            names = NAMES[mode]
            markers = sorted(segs)
            print(f"\n{mode}: mean (std) per marker")
            print(f"{'reading':<12}" + "".join(f"{'M' + str(m):>18}" for m in markers))
            for k, name in enumerate(names):
                cells, moved = [], False
                for m in markers:
                    a = segs[m][k] if k < len(segs[m]) else None
                    if not a or not a[0]:
                        cells.append(f"{'-':>18}")
                        continue
                    mean = a[1] / a[0]
                    sd = math.sqrt(max(a[2] / a[0] - mean * mean, 0.0))
                    moved = moved or a[3] != a[4]
                    cells.append(f"{mean:>11.1f} ({sd:>4.1f})")
                print(f"{name:<12}" + "".join(cells) + ("" if moved else "   (never moved)"))


def main():
    ap = argparse.ArgumentParser(description="AERIAL probe's readings to CSV")
    ap.add_argument("--port", help="the MIDI input port (part of its name)")
    ap.add_argument("--list", action="store_true", help="list the MIDI ports")
    ap.add_argument("--out", default="logs", help="the CSV files' folder")
    ap.add_argument("--seconds", type=float, default=0, help="stop after this long (0: at Ctrl-C)")
    a = ap.parse_args()
    try:
        import mido
    except ImportError:
        sys.exit("aerial_log: needs mido and python-rtmidi (pip install mido python-rtmidi)")
    names = mido.get_input_names()
    if a.list:
        print("\n".join(names) or "(no MIDI inputs)")
        return 0
    port = pick_port(names, a.port)
    if not port:
        sys.exit("aerial_log: no AERIAL FM-1 among the MIDI inputs (--list shows them; --port picks one)")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    files, writers = {}, {}
    stats = Stats()
    last_print, frames = 0.0, 0
    print(f"aerial_log: {port} -> {out}/aerial-{stamp}-*.csv (Ctrl-C ends)")
    try:
        with mido.open_input(port) as inp:
            t_end = time.time() + a.seconds if a.seconds > 0 else None
            while t_end is None or time.time() < t_end:
                msg = inp.poll()             # (polled: Ctrl-C reaches a waiting loop on Windows too)
                if msg is None:
                    time.sleep(0.002)
                    continue
                if msg.type != "sysex":
                    continue
                f = decode(msg.data)
                if not f:
                    continue
                frames += 1
                mode = f["mode"]
                if mode not in writers:
                    fh = open(out / f"aerial-{stamp}-{mode}.csv", "w", newline="", encoding="utf-8")
                    files[mode] = fh
                    writers[mode] = csv.writer(fh)
                    writers[mode].writerow(["pc_time", "t_ms", "dt_ms", "tune", "marker"] + NAMES[mode])
                writers[mode].writerow([f"{time.time():.3f}", f["t"], f["dt"], f["tune"], f["marker"]] +
                                       ["" if v is None else v for v in f["vals"]])
                stats.add(mode, f["marker"], f["vals"])
                now = time.time()
                if now - last_print >= 0.5:
                    last_print = now
                    shown = "  ".join(f"{n}={v}" for n, v in zip(NAMES[mode], f["vals"]) if v is not None)
                    print(f"{mode} {tune_text(mode, f['tune'])} M{f['marker']}  {shown}"[:200])
    except KeyboardInterrupt:
        pass
    finally:
        for fh in files.values():
            fh.close()
    print(f"\nether_log: {frames} frames")
    stats.report()
    return 0


if __name__ == "__main__":
    sys.exit(main())
