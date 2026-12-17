#!/usr/bin/env python3
"""Check the playlist WAV: no silence between tracks, the beats keep the tempo, each track keeps its pitch.

Usage: wavcheck.py FILE.wav
"""
import sys

import numpy as np
from scipy import signal

FS = 44100
HOP = 256                     # the analysis hop, frames
KICK = (40.0, 110.0)          # the kick's band


def rms_win(x, w=FS // 200):                 # 5 ms windows
    n = len(x) // w
    return np.sqrt(np.mean(x[: n * w].reshape(n, w) ** 2, axis=1))


def onsets(x):
    sos = signal.butter(4, KICK, "bandpass", fs=FS, output="sos")
    e = np.abs(signal.sosfiltfilt(sos, x))
    win = FS // 100                            # 10 ms envelope
    n = len(e) // win
    e = e[: n * win].reshape(n, win).mean(axis=1)
    med = np.median(e[e > 0]) if np.any(e > 0) else 1.0
    pk, _ = signal.find_peaks(e, height=med * 2.0, distance=int(0.25 * 100))
    return pk / 100.0, e


def pitch(x):
    f, p = signal.welch(x, FS, nperseg=8192)
    band = (f > 150) & (f < 350)
    if not np.any(p[band] > 0):
        return 0.0
    return f[band][np.argmax(p[band])]


def main():
    import wave

    w = wave.open(sys.argv[1], "rb")
    nch, sw, fs, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
    assert (nch, sw, fs) == (2, 2, FS), (nch, sw, fs)
    raw = w.readframes(n)
    st = np.frombuffer(raw, dtype=np.int16).astype(np.float64).reshape(-1, 2) / 32768.0
    mono = st.mean(axis=1)
    print("%s: %.1f s" % (sys.argv[1], len(mono) / FS))

    # 1. no silent gap: a 5 ms window's floor, away from the start and the end
    r = rms_win(mono)
    quiet = np.where(r < 1e-4)[0]
    gaps = []
    if len(quiet):
        runs = np.split(quiet, np.where(np.diff(quiet) != 1)[0] + 1)
        gaps = [(g[0] * 5.0 / 1000, len(g) * 5.0) for g in runs
                if 0.2 * FS / FS < g[0] * 5.0 / 1000 < len(mono) / FS - 0.2]
    print("silent windows under 0.0001:", len(quiet), "runs past the edges:", gaps[:8] if gaps else "none")

    # 2. the beats: the kick's intervals, per 10 s segment
    on, _ = onsets(mono)
    print("kick onsets:", len(on))
    iv = np.diff(on)
    seg = 10.0
    for t0 in np.arange(0, len(mono) / FS - seg, seg):
        m = (on >= t0) & (on < t0 + seg)
        if m.sum() < 4:
            print("  %4.0f-%4.0f s: %d beats" % (t0, t0 + seg, m.sum()))
            continue
        d = np.diff(on[m])
        med = np.median(d)
        bpm = 60.0 / med if med > 0 else 0
        print("  %4.0f-%4.0f s: %2d beats, median %.3f s = %.1f BPM" % (t0, t0 + seg, m.sum(), med, bpm))

    # 3. the pitch: the sine's frequency, per 4 s window away from the transitions
    for t0 in np.arange(1.0, len(mono) / FS - 4.0, 6.0):
        x = mono[int(t0 * FS): int((t0 + 4.0) * FS)]
        print("  pitch %4.0f s: %.1f Hz" % (t0, pitch(x)))


if __name__ == "__main__":
    main()
