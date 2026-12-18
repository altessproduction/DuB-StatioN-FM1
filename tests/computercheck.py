#!/usr/bin/env python3
"""Check computer.wav, the computer's audio recorded at the FM-1's output (tests/computer.txt).

The recording runs from just after usb_play starts: the two tones (60 Hz in the ISO's SUB band, 3 kHz in its MID
band) at the ISO's neutral for a second; the SUB kill for the next second; neutral again; the COMPUTER row at -12 dB
for a second; neutral; then usb_play off, silence. In 300 ms windows:
  - neutral: the two tones are there, at one level (they went in equal, the ISO is flat at neutral);
  - SUB killed: the 60 Hz drops hard (18 dB at least) and the 3 kHz stays (within 1 dB);
  - -12 dB: both tones drop 12 dB (within 1.5 dB) against the neutral;
  - off: silence (the whole signal under -70 dBFS).

Usage: computercheck.py computer.wav        (needs numpy and scipy)"""
import sys

import numpy as np
from scipy import signal
from scipy.io import wavfile

FS = 44100
WIN = 300                                  # the windows' length, ms


def levels(path):
    """the level, dBFS, of the 60 Hz and the 3 kHz tones (band-passed, 45-75 Hz and 2.8-3.2 kHz) and of the whole,
    a 300 ms window at a time"""
    fs, wav = wavfile.read(path)
    assert fs == FS, f"{path}: {fs} Hz, not {FS}"
    x = wav[:, 0].astype(float) if wav.ndim > 1 else wav.astype(float)
    x /= 32768.0 if np.abs(wav).max() < 32768 else 8388608.0
    tones = [signal.sosfiltfilt(signal.butter(4, band, btype="band", fs=fs, output="sos"), x)
             for band in ((45.0, 75.0), (2800.0, 3200.0))]
    nwin = int(len(x) * 1000.0 // FS // WIN)
    out = []
    for w in range(nwin):
        a, b = w * WIN * FS // 1000, (w + 1) * WIN * FS // 1000
        def db(y):
            return 10 * np.log10(np.mean(y[a:b] ** 2) + 1e-15)
        out.append((db(tones[0]), db(tones[1]), db(x)))
    return np.array(out)


def stretch(lv, a, b):
    """the median level of the windows from a to b ms"""
    return np.median(lv[a // WIN:b // WIN], axis=0)


def main(path):
    lv = levels(path)
    ok = True
    def check(cond, what):
        nonlocal ok
        ok &= bool(cond)
        print(("ok    " if cond else "FAIL  ") + what)
    neutral = stretch(lv, 300, 900)
    killed = stretch(lv, 1300, 2100)
    again = stretch(lv, 2350, 2850)
    att = stretch(lv, 3000, 3800)
    silent = stretch(lv, lv.shape[0] * WIN - 800, lv.shape[0] * WIN - 100)
    print(f"neutral 60 Hz {neutral[0]:.1f} dB, 3 kHz {neutral[1]:.1f} dB | killed {killed[0]:.1f}, {killed[1]:.1f} | "
          f"-12 dB {att[0]:.1f}, {att[1]:.1f} | off {silent[2]:.1f} dBFS")
    check(neutral[0] - silent[2] > 40.0 and neutral[1] - silent[2] > 40.0, "the computer's two tones reach the output")
    check(abs(neutral[0] - neutral[1]) < 1.5, "at the ISO's neutral they come out at one level")
    check(neutral[0] - killed[0] >= 18.0, f"the SUB kill drops the 60 Hz ({neutral[0] - killed[0]:.1f} dB)")
    check(abs(killed[1] - neutral[1]) < 1.0, "the SUB kill leaves the 3 kHz")
    check(abs((again - neutral)[0]) < 1.0 and abs((again - neutral)[1]) < 1.0, "the next press lets the band through again")
    check(abs((again - att)[0] - 12.0) < 1.5 and abs((again - att)[1] - 12.0) < 1.5,
          f"the COMPUTER row at -12 dB drops both by 12 dB ({(again - att)[0]:.1f}, {(again - att)[1]:.1f})")
    check(silent[2] < -70.0, f"usb_play off is silence ({silent[2]:.1f} dBFS)")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main(sys.argv[1])
