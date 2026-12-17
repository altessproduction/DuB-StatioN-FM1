#!/usr/bin/env python3
"""Check the filter WAV: the music keeps playing under the filter, and neither death signature of the
old broken SVF appears — no full-scale window (its squeal), no digital silence (its NaN aftermath).

Usage: filtcheck.py FILE.wav
"""
import sys
import wave

import numpy as np

FS = 44100
FULL_SCALE = 20000               # a 5 ms window past this is a full-scale squeal (the music peaks ~16k)
DEAD = 20.0                      # a 100 ms window under this, late in the take, is the music gone


def windows(x, n):
    w = x[: len(x) // n * n].reshape(-1, n)
    return np.sqrt(np.mean(w.astype(np.float64) ** 2, axis=1))


def main(path):
    with wave.open(path, "rb") as w:
        nch = w.getnchannels()
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, nch).mean(axis=1)
    t = len(x) / FS
    rms5 = windows(x, FS // 200)                 # 5 ms windows: a squeal shows here first
    rms100 = windows(x, FS // 10)                # 100 ms windows: the music's own pace
    hot = int(np.argmax(rms5 > FULL_SCALE)) if np.any(rms5 > FULL_SCALE) else -1
    tail = rms100[-5:]                           # the last half second
    dead_tail = int(np.sum(tail < DEAD))
    print(f"{path}: {t:.1f}s, worst 5 ms window rms {rms5.max():.0f}, last 500 ms rms {tail.mean():.0f}")
    if hot >= 0:
        print(f"FAIL: full-scale window at {hot * 5:.0f} ms (rms {rms5[hot]:.0f}): the filter blew up")
        return 1
    if dead_tail == len(tail):
        print("FAIL: the music is gone at the end: the deck died")
        return 1
    print("ok: no full-scale window, the music plays on")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
