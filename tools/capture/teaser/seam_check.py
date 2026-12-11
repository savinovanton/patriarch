#!/usr/bin/env python3
"""Seam check for a teaser mp4: mean absolute difference of consecutive frames, outliers listed with timestamps.

  python seam_check.py video.mp4 [--ffmpeg path] [--fps 60] [--sigma 6] [--at 21.0 --at 38.2]

Frames are decoded to 240x135 gray through ffmpeg (needs Pillow). A frame pair is an outlier when its difference is
more than `sigma` robust deviations (median absolute deviation) above the median of the neighbouring +-0.5 s, i.e.
a jump that is not explained by the normal motion around it. Dissolves are smooth (small steady differences), a hard
cut or a scale/position jump shows as a spike. Exit code 1 when spikes are found, except at --allow times (intended
cuts, +-0.1 s).
"""
from __future__ import annotations

import argparse
import statistics
import subprocess
import sys

from PIL import Image, ImageChops, ImageStat

W, H = 240, 135


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("video")
    ap.add_argument("--ffmpeg", default=r"D:\patriarch-teaser\ffmpeg\ffmpeg-9.1-essentials_build\bin\ffmpeg.exe")
    ap.add_argument("--fps", type=float, default=0, help="analysis rate (default: native)")
    ap.add_argument("--sigma", type=float, default=6.0)
    ap.add_argument("--min-diff", type=float, default=2.5, help="ignore spikes below this absolute mean difference")
    ap.add_argument("--allow", type=float, action="append", default=[], help="intended hard cut times (s)")
    ap.add_argument("--at", type=float, action="append", default=[], help="also print the difference curve around these times")
    a = ap.parse_args()

    vf = f"scale={W}:{H}:flags=area,format=gray" + (f",fps={a.fps}" if a.fps else "")
    p = subprocess.Popen([a.ffmpeg, "-v", "error", "-i", a.video, "-vf", vf, "-f", "rawvideo", "-pix_fmt", "gray", "-"],
                         stdout=subprocess.PIPE)
    prev, diffs = None, []
    while True:
        buf = p.stdout.read(W * H)
        if len(buf) < W * H:
            break
        im = Image.frombytes("L", (W, H), buf)
        if prev is not None:
            diffs.append(ImageStat.Stat(ImageChops.difference(im, prev)).mean[0])
        prev = im
    p.wait()
    rate = a.fps or 60.0
    if not a.fps:  # native rate from ffprobe-less estimate: ask ffmpeg once
        r = subprocess.run([a.ffmpeg, "-i", a.video], capture_output=True, text=True, errors="replace").stderr
        import re
        m = re.search(r"(\d+(?:\.\d+)?) fps", r)
        rate = float(m.group(1)) if m else 60.0
    n = len(diffs)
    print(f"{n} frame pairs at {rate:g} fps, median diff {statistics.median(diffs):.3f}, max {max(diffs):.3f}")
    win = int(rate * 0.5)
    bad = []
    for i, d in enumerate(diffs):
        nb = diffs[max(0, i - win):i] + diffs[i + 1:i + 1 + win]
        if not nb:
            continue
        med = statistics.median(nb)
        mad = statistics.median(abs(x - med) for x in nb) or 0.05
        t = (i + 1) / rate
        if d > med + a.sigma * 1.4826 * mad and d >= a.min_diff:
            bad.append((t, d, med))
    shown = 0
    for t, d, med in bad:
        ok = any(abs(t - x) <= 0.1 for x in a.allow)
        print(f"  {'intended cut' if ok else 'SPIKE      '} t={t:7.3f} s  diff={d:6.2f}  neighbourhood median={med:5.2f}")
        shown += 0 if ok else 1
    for c in a.at:
        i0 = int(c * rate)
        print(f"curve around {c:.2f} s: " + " ".join(f"{x:.1f}" for x in diffs[max(0, i0 - 15):i0 + 30]))
    print("spikes:", shown)
    sys.exit(1 if shown else 0)


if __name__ == "__main__":
    main()
