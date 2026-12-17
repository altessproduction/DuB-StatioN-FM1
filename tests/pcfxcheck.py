#!/usr/bin/env python3
"""DuBStatioN tests: the computer's channel (tests/pcfx.txt).

While the port is the computer's, HOME's four knobs are the channel's: K1 the volume (the decks' audio taper,
0..100), K2 the LOW shelf (250 Hz, +-12 dB), K3 the HIGH shelf (4 kHz, +-12 dB), K4 the DJ filter (-16..16, the
deck's own sweep: low pass .. bypass .. high pass). The scenario plays pc_in.wav (60 Hz and 3 kHz at -9 dBFS
each, dual mono) and walks the knobs through seven stages; this checker reads the recording, measures each
stage's two tones against the boot defaults and expects:

  2  the fader at 50: both tones -12 dB (the taper's square)
  3  the LOW at -12: the 60 Hz down 12, the 3 kHz untouched
  4  the HIGH at +12: the 3 kHz up (the shelf's knee at 4 kHz), the 60 Hz untouched
  5  the filter full low: the 3 kHz gone (the low pass at 200 Hz), the 60 Hz stays
  6  the filter full high: the 60 Hz gone (the high pass at 8 kHz), the 3 kHz dimmed but there
  7  the filter off: both tones back

The stages are read off the scenario itself: the wav line starts the clock, each turn ends a stage and, after
its cost and 0.35 s of settle, starts the next; the '# N.' comments name them, the number being the stage.

Usage: pcfxcheck.py pcfx.wav tests/pcfx.txt"""
import os
import re
import sys

import numpy as np
from scipy.io import wavfile


def stages(path):
    """the stage spans [(name, start, end)], read off the scenario (see the module's docstring). A turn ends the
    open stage; turns that follow each other with no wait of 250 ms or more between them are one boundary (a
    stage may be opened by two knobs: the fader back, then the shelf down); the first wait of 250 ms or more
    after the last turn of a boundary opens the next stage, the settle being part of it"""
    names = [n.strip() for _, n in re.findall(r"^# (\d+)\. (.+)$", open(path).read(), re.M)]
    edges = [0.0]
    t = None
    boundary = False
    pc_off = None
    for line in open(path):
        w = line.split()
        if not w or w[0].startswith("#"):
            continue
        if t is None:
            if w[0] == "wav":
                t = 0.0
            continue
        if w[0] == "wait":
            t += int(w[1]) / 1000.0
            if boundary and int(w[1]) >= 250:
                edges.append(t)                        # the next stage starts after the settle
                boundary = False
        elif w[0] in ("turn", "spin"):
            ms = int(w[3]) if len(w) > 3 else 80
            if not boundary:
                edges.append(t)                        # the open stage ends where this turn starts
            t += abs(int(w[2])) * ms / 1000.0
            boundary = True
        elif w[0] == "usb_play" and w[1] == "off":
            pc_off = t
        elif w[0] == "wavstop":
            edges.append(pc_off if pc_off is not None else t)
    assert len(names) == len(edges) // 2, f"{len(names)} named stages, {len(edges) // 2} in the scenario"
    return [(names[i], edges[2 * i] + 0.15, edges[2 * i + 1] - 0.15) for i in range(len(names))]


def tone_db(m, fs, f, a, b):
    """the tone's level, dBFS, over [a, b] seconds of the mono mean (the recording is dual mono)"""
    x = m[int(a * fs):int(b * fs)]
    n = np.arange(len(x))
    amp = 2.0 * abs((x * np.exp(-2j * np.pi * f * n / fs)).mean())
    return 20.0 * np.log10(max(amp, 1e-9))


def main(path, scenario):
    sr, x = wavfile.read(path)
    assert sr == 44100, f"{path}: {sr} Hz"
    m = x.astype(np.float64).mean(axis=1) / 32768.0
    st = stages(scenario)
    assert len(st) == 7, f"{len(st)} stages, 7 expected"
    lv = {}
    for k, (name, a, b) in enumerate(st, 1):
        lv[k] = (tone_db(m, sr, 60.0, a, b), tone_db(m, sr, 3000.0, a, b))
        print(f"stage {k} ({name.split(':')[0] if ':' in name else name[:34]}): 60 Hz {lv[k][0]:6.1f} dBFS, "
              f"3 kHz {lv[k][1]:6.1f} dBFS")
    d = lambda k: (lv[k][0] - lv[1][0], lv[k][1] - lv[1][1])          # the deltas against the boot defaults
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("  ok " if cond else "  FAIL ") + what)
        ok = ok and cond

    check(abs(lv[1][0] - lv[1][1]) < 1.5 and lv[1][0] > -22.0,
          "the boot defaults: both tones at their level, one the other's equal")
    check(all(-13.0 <= d(2)[i] <= -11.0 for i in (0, 1)), "the fader at 50: both tones -12 dB (the taper's square)")
    check(-13.0 <= d(3)[0] <= -11.0 and -1.5 <= d(3)[1] <= 1.5,
          "the LOW at -12: the 60 Hz down 12, the 3 kHz untouched")
    check(1.5 <= d(4)[1] <= 8.0 and -1.5 <= d(4)[0] <= 1.5,
          "the HIGH at +12: the 3 kHz up, the 60 Hz untouched")
    check(d(5)[1] <= -25.0 and d(5)[0] >= -2.0,
          "the filter full low: the 3 kHz gone, the 60 Hz stays")
    check(d(6)[0] <= -30.0 and -21.5 <= d(6)[1] <= -15.0,
          "the filter full high: the 60 Hz gone, the 3 kHz at the high pass's knee (-19 dB at 8 kHz)")
    check(all(-1.5 <= d(7)[i] <= 1.5 for i in (0, 1)), "the filter off: both tones back at their level")
    print("pcchan: all green") if ok else sys.exit("pcchan: FAILED")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else
         os.path.join(os.path.dirname(os.path.abspath(__file__)), "pcfx.txt"))
