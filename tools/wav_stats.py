#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A host render's numbers: per WAV file its RMS and peak (dBFS), the largest step between two samples (a click shows
as a step far above the signal's usual), and the RMS per 0.5 s (does the level stay steady?).
    python tools/wav_stats.py FILE.wav ..."""
import math, struct, sys, wave

def stats(path):
    w = wave.open(path)
    n, ch, sw = w.getnframes(), w.getnchannels(), w.getsampwidth()
    raw = w.readframes(n)
    if sw == 4:
        x = struct.unpack(f"<{n * ch}i", raw); full = 2 ** 31
    elif sw == 3:
        x = [int.from_bytes(raw[i:i + 3], "little", signed=True) for i in range(0, len(raw), 3)]; full = 2 ** 23
    else:
        x = struct.unpack(f"<{n * ch}h", raw); full = 2 ** 15
    left = [v / full for v in x[0::ch]]
    db = lambda v: 20 * math.log10(v) if v > 0 else -999
    rms = math.sqrt(sum(v * v for v in left) / max(len(left), 1))
    steps = [abs(left[i] - left[i - 1]) for i in range(1, len(left))]
    steps_sorted = sorted(steps)
    seg = int(w.getframerate() * 0.5)
    per = [db(math.sqrt(sum(v * v for v in left[i:i + seg]) / seg)) for i in range(0, len(left) - seg + 1, seg)]
    print(f"{path}: {len(left) / w.getframerate():.1f} s  rms {db(rms):.1f} dBFS  peak {db(max(map(abs, left))):.1f} dBFS  "
          f"step max {max(steps):.4f} (99.9% {steps_sorted[int(len(steps) * 0.999)]:.4f})  per 0.5 s: "
          + " ".join(f"{v:.1f}" for v in per))

for p in sys.argv[1:]:
    stats(p)
