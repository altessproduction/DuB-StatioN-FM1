#!/usr/bin/env python3
"""DuBStatioN tests: the MP3 tracks the simulator plays.

Each track is a drum pattern at a known tempo (a kick on every beat, a snare on beats 2 and 4, hats on the eighths)
over a sustained sine of its own frequency, so that what comes out of the simulator can be checked: the kick's
period is the tempo, the sine's frequency is the pitch (it stays when the key is locked, it moves when it is not).
The names go in ID3v2 tags (title, artist, TBPM), in both the formats music has: v2.3 (UTF-16) and v2.4 (UTF-8).

Usage: mkmp3.py OUT_DIR        (needs numpy, scipy and ffmpeg with libmp3lame)"""
import os
import subprocess
import sys

import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, lfilter

SR = 44100

# name, bpm, the sine's frequency, seconds, tags
TRACKS = [
    ("01 - Soiree A.mp3", 120.0, 220.00, 32.0, dict(title="Soiree A", artist="Test Un", TBPM="120"), "v23"),
    ("02 - Soiree B.mp3", 128.0, 246.94, 32.0, dict(title="Soiree B", artist="Test Deux", TBPM="128"), "v24"),
    ("03 - Soiree C.mp3", 124.0, 261.63, 24.0, dict(title="Soiree C", artist="Test Trois"), "v23"),
    ("04 - Lente.mp3", 90.0, 196.00, 24.0, dict(title="Lente", artist="Test Quatre", TBPM="90"), "v24"),
    ("05 - Rapide.mp3", 150.0, 293.66, 24.0, dict(title="Rapide", artist="Test Cinq", TBPM="150"), "v23"),
]


def pattern(bpm, tone, seconds, seed):
    n = int(seconds * SR)
    beat = 60.0 / bpm
    out = np.zeros((n, 2))
    rng = np.random.default_rng(seed)
    tk = np.arange(int(0.25 * SR)) / SR
    kick = np.sin(2 * np.pi * np.cumsum(45.0 + 150.0 * np.exp(-tk * 30.0)) / SR) * np.exp(-tk * 20.0)
    b_, a_ = butter(2, [1200.0 / (SR / 2), 5000.0 / (SR / 2)], btype="band")
    snare = lfilter(b_, a_, rng.standard_normal(int(0.12 * SR))) * np.exp(-np.arange(int(0.12 * SR)) / SR * 30.0)
    snare /= np.max(np.abs(snare))
    hat = lfilter(b_, a_, rng.standard_normal(int(0.05 * SR))) * np.exp(-np.arange(int(0.05 * SR)) / SR * 90.0)
    hat /= np.max(np.abs(hat))
    nb = int(seconds / beat + 1e-6)
    for b in range(nb):
        at = int(round(b * beat * SR))
        if at >= n:
            break
        for sig, amp in ((kick, 0.9),) + (((snare, 0.22),) if b % 4 in (1, 3) else ()):
            seg = sig[: n - at]
            out[at : at + len(seg)] += amp * seg[:, None]
        at8 = at + int(round(beat * SR / 2))
        if at8 < n:
            seg = hat[: n - at8]
            out[at8 : at8 + len(seg)] += 0.07 * seg[:, None]
    out += 0.2 * np.sin(2 * np.pi * tone * np.arange(n) / SR)[:, None]
    fade = int(0.01 * SR)
    ramp = np.linspace(0.0, 1.0, fade)
    out[:fade] *= ramp[:, None]
    out[-fade:] *= ramp[::-1][:, None]
    return out


def main():
    out_dir = sys.argv[1]
    os.makedirs(out_dir, exist_ok=True)
    for k, (name, bpm, tone, seconds, tags, ver) in enumerate(TRACKS):
        pcm = (pattern(bpm, tone, seconds, k + 1) * 32767 * 0.9).astype(np.int16)
        base = os.path.splitext(name)[0]
        wav = os.path.join(out_dir, base + ".wav")
        mp3 = os.path.join(out_dir, name)
        wavfile.write(wav, SR, pcm)
        cmd = ["ffmpeg", "-y", "-loglevel", "error", "-i", wav, "-codec:a", "libmp3lame", "-b:a", "128k"]
        for key, val in tags.items():
            cmd += ["-metadata", f"{key}={val}"]
        if ver == "v23":
            cmd += ["-id3v2_version", "3"]
        cmd += [mp3]
        subprocess.run(cmd, check=True)
        os.remove(wav)
        print(f"{name}: {bpm:g} BPM, sine {tone:g} Hz, {seconds:g} s, ID3v2.{ver[2:]}, {os.path.getsize(mp3)} bytes")


if __name__ == "__main__":
    main()
