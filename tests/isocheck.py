#!/usr/bin/env python3
"""Check iso.wav and reverb.wav, the ISO filter's and the reverb's recordings (tests/iso.txt, tests/reverb.txt).

iso.wav: the music plays, the SUB kill comes on for a couple of seconds and, later, the BASS kill:
there must be a stretch where the killed band drops hard against the level it reaches when it passes
(the loud stretches' 90th percentile) while the bands above stay — the kill's hole, and no leak —
and the hole must not swallow the recording (the kills are bounded).

reverb.wav: the first stretch plays dry, the second at DW 80. The wet adds to the dry and fills the
music's own gaps, so the level in the reverb's band (0.8-6 kHz) must come up measurably.

Usage: isocheck.py iso.wav reverb.wav
"""
import sys

import numpy as np
from scipy import signal
from scipy.io import wavfile

FS = 44100
WIN = 300                      # the windows' length, ms


def bands(path, edges):
    """the level, dB, of the frequency bands the edges cut, a 300 ms window at a time. The long
    window keeps a killed band's loud neighbour out of the measurement: a short one reads the
    neighbour through spectral leakage, and the kill looks like a leak"""
    fs, wav = wavfile.read(path)
    x = wav[:, 0].astype(float) if wav.ndim > 1 else wav.astype(float)
    f, t, z = signal.stft(x, fs, nperseg=8192, noverlap=8192 - 1024)
    p = np.abs(z) ** 2
    nwin = max(1, int(t[-1] * 1000.0 // WIN))
    out = []
    for lo, hi in edges:
        m = (f >= lo) & (f < hi)
        levels = []
        for w in range(nwin):
            a = np.searchsorted(t, w * WIN / 1000.0)
            b = np.searchsorted(t, (w + 1) * WIN / 1000.0)
            levels.append(10 * np.log10(np.mean(p[m][:, a:b]) + 1e-12) if b > a else -120.0)
        out.append(np.array(levels))
    return out, nwin


def check_iso(path):
    print(f"iso: {path}")
    # the edges as the knobs left them: SUB < 109.5 < BASS < 490 < MID < 2793 < TOP (the defaults)
    (sub, bass, mid, top), nw = bands(path, [(30, 90), (150, 400), (600, 2700), (3000, 9500)])
    for name, band, other in (("SUB", sub, mid), ("BASS", bass, mid)):
        ref = np.percentile(band, 90)          # the band's level while it passes, loud stretches
        oref = np.percentile(other, 90)
        hole = band < ref - 10.0
        first = next((i for i in range(len(hole) - 5) if hole[i:i + 6].all()), -1)
        if first < 0:
            print(f"FAIL iso {name}: no stretch where the band dropped (its top {ref:.1f} dB)")
            return 1
        oh = np.percentile(other[first:first + 6], 90)   # the bands above, their loud beats, in the hole
        if oh < oref - 6.0:
            print(f"FAIL iso {name}: the bands above dropped with it (a leak)")
            return 1
        print(f"  ok {name}: the band drops {ref - band[first:first + 6].min():.1f} dB, "
              f"the bands above stay within {oref - oh:.1f} dB of their own level")
    if hole.sum() > nw // 2:
        print("FAIL iso: the hole swallows half the recording")
        return 1
    print("  ok neutral: the music is whole around the kills")
    return 0


def check_reverb(path):
    print(f"reverb: {path}")
    (band,), _ = bands(path, [(800, 6000)])
    dry = band[4:8]                # 1.2 .. 2.4 s: dry
    wet = band[13:19]              # 3.9 .. 5.7 s: DW 80
    d, w = np.median(dry), np.median(wet)
    if w < d + 1.0:
        print(f"FAIL reverb: the wetted stretch is not louder in the reverb's band ({d:.1f} -> {w:.1f} dB)")
        return 1
    print(f"  ok wet: the reverb's band is up {w - d:.1f} dB with DW at 80")
    return 0


if __name__ == "__main__":
    r = 0
    if len(sys.argv) > 1:
        r |= check_iso(sys.argv[1])
    if len(sys.argv) > 2:
        r |= check_reverb(sys.argv[2])
    sys.exit(r)
