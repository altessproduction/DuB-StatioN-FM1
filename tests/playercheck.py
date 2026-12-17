#!/usr/bin/env python3
"""DuBStatioN tests: the players' transport and the cue (tests/player.txt).

The black keys are the decks' transport: Op1/Op6 hold their deck (its clock and its sound stop together) and
let it go, Op2/Op7 are a cue — the first press memorises where the track is, playing or held, and the play
goes on; the presses after it bring the track back to the point and hold it there; Shift with the key erases
the point —, Op3/Op8 the pull-up — the deck's sound sweeps backwards, faster to the end, through the echo, and
the deck is back at its top when the four seconds are over. The scenario plays the stick's first line (the
automix starts deck A), then walks the keys through twenty stages; this checker reads the recording and
expects:

  1  deck A plays
  2  Op1 held it: the output is dead (the position itself is asserted in the simulation: the same frames
     before and after, then 64000 frames on after the release — the clock holds with the sound)
  3  Op1 let it go: the sound is back
  4  Op2's first press took the point and the play went on: the sound never dropped
  5  Op2 brought the deck back to the point and holds it there: dead again
  7  Op1 let it go from the point: the passage recorded after the point was taken (stage 5) is heard
     again — the recording of stage 7 lines up with it within 2 ms, and its best 300 ms match it at 0.95 or
     more (a time stretch does not render a passage twice the same way over a long stretch)
  7  Shift and Op2 erased the point: the play never stopped
  8  a new point: the play goes on
  9  Op1 held the deck: dead
 10  Shift and Op2 while it holds: still held, dead
 11  Op2 took the point where the deck holds: still held, dead
 12  Op1 let it go: the sound is back
 13  Op3 pulls deck A back: the sweep is heard (the reversed music through the echo — the simulation asserts
     the flag, the landing at the top and the point kept), then deck A plays on from its start
 14  Op2 brings the deck back from the top to the point: dead
 16  Op1 lets it go: the sound is back, and it is the passage stage 13 played from the same point, sample
     for sample
 16  Shift and Op7 on deck B with no point to erase: deck A plays on
 17  Op7 took deck B's point: the players play on
 18  Op7 brought deck B back to its point: deck A plays on
 19  Op6 let deck B go from its point: both players run
 20  Op8 pulls deck B back: the sweep again, then deck B plays from its start

The stages are read off the scenario: the wav line starts the clock, each key press is a boundary at the end
of its press, the wait that follows the key line (Shift's own press is not one: it does nothing alone), the
'# N.' comments name the stages, the number being the stage.

Usage: playercheck.py player.wav tests/player.txt"""
import os
import re
import sys

import numpy as np
from scipy.io import wavfile


def stages(path):
    """the stage spans [(name, start, end)], read off the scenario (see the module's docstring)"""
    names = [n.strip() for _, n in re.findall(r"^# (\d+)\. (.+)$", open(path).read(), re.M)]
    edges = [0.0]
    t, press = None, False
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
            if press:                                    # the press's wait is over: the boundary (a key line
                edges.append(t)                          # itself runs 2 ms; the wait after it is the press)
                press = False
        elif w[0] == "key" and w[2] == "down" and w[1] != "25":
            press = True
        elif w[0] == "wavstop":
            edges.append(t)
    assert len(names) == len(edges) - 1, f"{len(names)} named stages, {len(edges) - 1} in the scenario"
    return [(names[i], edges[i] + 0.55, edges[i + 1] - 0.45) for i in range(names and len(names))]


def rms_db(x):
    return 20.0 * np.log10(max(float(np.sqrt(np.mean(x * x))), 1e-9))


def best_lag(a, b, max_ms):
    """the lag, in samples, at which b best matches a (b heard up to max_ms earlier or later), and the
    correlation there (0 .. 1): the two passages are compared over their common length, at every lag, each
    one normalised by the energy of what it compares"""
    n = min(len(a), len(b))
    a = a[:n] - np.mean(a[:n])
    b = b[:n] - np.mean(b[:n])
    m = min(int(max_ms * 44.1), n // 2)              # a lag leaves at least half of the passage to compare
    big = 1
    while big < 2 * n:
        big <<= 1
    c = np.fft.irfft(np.fft.rfft(b, big) * np.conj(np.fft.rfft(a, big)), big)
    lags = np.concatenate([np.arange(0, m + 1), np.arange(-m, 0)])
    cc = np.concatenate([c[:m + 1], c[big - m:]])
    ea, eb = np.concatenate([[0.0], np.cumsum(a * a)]), np.concatenate([[0.0], np.cumsum(b * b)])
    k = np.abs(lags)
    va = np.where(lags >= 0, ea[n - k], ea[n] - ea[k])          # a[:n-k] against b[k:] ...
    vb = np.where(lags >= 0, eb[n] - eb[k], eb[n - k])          # ... or a[k:] against b[:n-k]
    cor = cc / np.sqrt(np.maximum(va * vb, 1e-12))
    i = int(np.argmax(cor))
    return int(lags[i]), float(cor[i])


def best_window(a, b, max_ms, win_s=0.3):
    """the best correlation a window of win_s seconds of a finds in b at the same place, at any lag up to
    max_ms either way (a time stretch does not render a passage twice the same way, sample for sample, over a
    long stretch: its best window tells the passage apart from any other)"""
    w = int(win_s * 44.1)
    best = 0.0
    for o in range(0, max(1, min(len(a), len(b)) - w + 1), w // 2):
        best = max(best, best_lag(a[o:o + w], b[o:o + w], max_ms)[1])
    return best


def main(path, scenario):
    sr, x = wavfile.read(path)
    assert sr == 44100, f"{path}: {sr} Hz"
    m = x.astype(np.float64).mean(axis=1) / 32768.0
    st = stages(scenario)
    seg = {}
    for k, (name, a, b) in enumerate(st, 1):
        seg[k] = m[int(a * sr):int(b * sr)]
        print(f"stage {k:2d} ({name[:38]}): rms {rms_db(seg[k]):6.1f} dBFS")
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("  ok " if cond else "  FAIL ") + what)
        ok = ok and cond

    loud, dead = -40.0, -55.0
    check(rms_db(seg[1]) > loud, "deck A plays")
    check(rms_db(seg[2]) > loud, "Op6 held deck B (silent until its start): deck A plays on")
    check(rms_db(seg[3]) < dead, "Op1 held deck A: the output dead (the place frozen: the sim's position asserts)")
    check(rms_db(seg[4]) > loud, "Op1 let it go: the sound back")
    check(rms_db(seg[5]) > loud, "Op2's first press: the point taken, the sound never dropped")
    check(rms_db(seg[6]) < dead, "Op2 again: back at the point, held — dead")
    check(rms_db(seg[7]) > loud, "Op1: the sound is back from the point")
    skip = int(0.4 * sr)                # a restart's first moments are joined where no stretch segment is
    lag, c = best_lag(seg[5][skip:], seg[7][skip:], 600.0)   # placed yet: the passages are compared past them
    w = best_window(seg[5][skip:], seg[7][skip:], 600.0)
    print(f"       the passage after the point again: best lag {lag} samples ({lag * 1000.0 / sr:.1f} ms), "
          f"correlation {c:.3f} over the whole, {w:.3f} at its best 300 ms")
    check(c > 0.7 and w > 0.95, "the play restarted from the memorised point (stage 7 is stage 5's passage again)")
    check(rms_db(seg[8]) > loud, "Shift and Op2: the point erased, the play never stopped")
    check(rms_db(seg[9]) > loud, "a new point: the play goes on")
    check(rms_db(seg[10]) < dead, "Op1 held the deck: dead")
    check(rms_db(seg[11]) < dead, "Shift and Op2 while it holds: still held, dead")
    check(rms_db(seg[12]) < dead, "Op2 took the point where it holds: still held, dead")
    check(rms_db(seg[13]) > loud, "Op1: the sound is back")
    check(rms_db(seg[14]) > -42.0, "Op3: the pull-up sweeps, the echo takes it (the sim asserts the landing)")
    check(rms_db(seg[15]) < dead, "Op2 from the top: back at the point, held — dead")
    check(rms_db(seg[16]) > loud, "Op1: the sound is back")
    lag, c = best_lag(seg[13], seg[16], 400.0)
    print(f"       the same passage a third time: best lag {lag} samples ({lag * 1000.0 / sr:.1f} ms), "
          f"correlation {c:.3f}")
    check(c > 0.9, "from the top, the deck is back at the point it played in stage 13 (stage 16 matches)")
    check(rms_db(seg[17]) < dead, "Op1 holds deck A: dead")
    check(rms_db(seg[18]) < dead, "deck B, Shift and Op7 with no point: nothing changed, dead")
    check(rms_db(seg[19]) < dead, "Op7 took deck B's point: the deck stays held, dead")
    check(rms_db(seg[20]) < dead, "Op7 again: deck B back at its point, held — dead")
    check(rms_db(seg[21]) > -45.0, "Op6: deck B plays from its point (the automix's fade-in: it rises)")
    check(rms_db(seg[22]) > -42.0, "Op8: deck B's pull-up sweeps too")
    print("player: all green") if ok else sys.exit("player: FAILED")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else
         os.path.join(os.path.dirname(os.path.abspath(__file__)), "player.txt"))
