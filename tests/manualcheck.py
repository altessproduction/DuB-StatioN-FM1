#!/usr/bin/env python3
"""DuBStatioN tests: the manual mode (tests/manual.txt).

With the automix off each deck is the user's: SAVE puts the highlighted track on deck A, Shift+SAVE on deck B,
the deck waits at its top and nothing starts by itself; Op1/Op6 hold and let go each deck alone (both may play
together, each at its own fader), Op2/Op7 the cue as on any deck, Op3/Op8 the pull-up. A playlist left open by
the automix is let go the moment the automix is switched off: the playing track ends unheard after itself, the
loaded one waits, and the transport keys take the decks back (Op6 starts the loaded one, Op1 plays the finished
one from its top again). The checker reads the recording and expects, stage by stage (the stages are read off
the scenario's '# N. name' comments; the time at each comment is the waits accumulated from the wav line, the
presses costing their 2 ms):

  1  deck A loaded: it waits at its top — the output is dead (nothing plays by itself)
  2  Op1: deck A plays
  3  Shift+SAVE loaded deck B under deck A's play: deck A plays on alone
  4  Op6: deck B plays too — the two together are louder than deck A alone (stage 3)
  5  Op1: deck A holds — deck B alone
  6  Op1: deck A plays again — both
  7  Op7 took deck B's cue where B is: the play goes on
  8  Op7 brought deck B back to its point and holds it: deck A alone
  9  Op1 holds deck A too: the output is dead (both held)
 10  Op6: deck B plays from its point, deck A held — and it is the passage stage 7 played past the point
     (its best 300 ms match at 0.95 or more; the whole span less, a time stretch does not render a passage
     twice the same way over a long stretch)
 11  Op1: deck A plays again — both
 12  Op3: deck A's pull-up sweeps through the echo (the simulation asserts the flag and the landing)
 13  deck A is back at its top and plays — both
 14  the playlist opened (the automix on): deck A plays its track alone, deck B loads the next
 15  the automix off, mid-track: deck A plays on alone (the plan lets the decks go)
 16  deck A's track is over: the output is dead — nothing started by itself, deck B still waits
 17  Op6: the user starts deck B — deck B alone
 18  Op1: deck A plays from its top again — the two together are louder than deck B alone (stage 17)

Usage: manualcheck.py manual.wav tests/manual.txt"""
import os
import re
import sys

import numpy as np
from scipy.io import wavfile


def stages(path):
    """the stage spans [(name, start, end)], read off the scenario: the time at each '# N. name' comment is the
    waits accumulated from the wav line (a press line costs its 2 ms); a stage's own press is heard within 300 ms
    of its comment (the scan), the next one cannot be heard before its own comment"""
    names, times = [], []
    t = None
    for line in open(path):
        w = line.split()
        m = re.search(r"#\s*(\d+)\.\s*([^#]+?)\s*$", line)
        if t is None:
            if w and w[0] == "wav":
                t = 0.0
            continue
        if m:
            names.append(m.group(2))
            times.append(t)
        if not w:
            continue
        if w[0] == "wait":
            t += int(w[1]) / 1000.0
        elif w[0] in ("key", "press", "release", "tap", "tapkey"):
            t += 0.002
        elif w[0] == "wavstop":
            times.append(t)
            break
    assert len(names) == len(times) - 1, f"{len(names)} named stages, {len(times) - 1} spans"
    return [(names[i], times[i] + 0.40, times[i + 1] - 0.05) for i in range(len(names))]


def rms_db(x):
    return 20.0 * np.log10(max(float(np.sqrt(np.mean(x * x))), 1e-9))


def best_lag(a, b, max_ms):
    """the lag, in samples, at which b best matches a (b heard up to max_ms earlier or later), and the
    correlation there (0 .. 1)"""
    n = min(len(a), len(b))
    a = a[:n] - np.mean(a[:n])
    b = b[:n] - np.mean(b[:n])
    m = min(int(max_ms * 44.1), n // 2)
    big = 1
    while big < 2 * n:
        big <<= 1
    c = np.fft.irfft(np.fft.rfft(b, big) * np.conj(np.fft.rfft(a, big)), big)
    lags = np.concatenate([np.arange(0, m + 1), np.arange(-m, 0)])
    cc = np.concatenate([c[:m + 1], c[big - m:]])
    ea = np.concatenate([[0.0], np.cumsum(a * a)])
    eb = np.concatenate([[0.0], np.cumsum(b * b)])
    k = np.abs(lags)
    va = np.where(lags >= 0, ea[n - k], ea[n] - ea[k])
    vb = np.where(lags >= 0, eb[n] - eb[k], eb[n - k])
    cor = cc / np.sqrt(np.maximum(va * vb, 1e-12))
    i = int(np.argmax(cor))
    return int(lags[i]), float(cor[i])


def best_window(a, b, max_ms, win_s=0.3):
    """the best correlation a window of win_s seconds of a finds in b at the same place, at any lag up to
    max_ms either way (a time stretch does not render a passage twice the same way, sample for sample)"""
    w = int(win_s * 44.1)
    best = 0.0
    for o in range(0, max(1, min(len(a), len(b)) - w + 1), max(w // 2, 1)):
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
        print(f"stage {k:2d} ({name[:44]}): rms {rms_db(seg[k]):6.1f} dBFS")
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("  ok " if cond else "  FAIL ") + what)
        ok = ok and cond

    loud, dead = -40.0, -55.0
    check(rms_db(seg[1]) < dead, "deck A loaded: it waits at its top, nothing plays by itself — dead")
    check(rms_db(seg[2]) > loud, "Op1: deck A plays")
    check(rms_db(seg[3]) > loud, "Shift+SAVE loaded deck B under the play: deck A plays on alone")
    check(rms_db(seg[4]) > loud and rms_db(seg[4]) > rms_db(seg[3]) + 1.0,
          "Op6: deck B plays too — the two together are louder than deck A alone")
    check(rms_db(seg[5]) > loud, "Op1 held deck A: deck B alone")
    check(rms_db(seg[6]) > loud, "Op1: deck A plays again, both")
    check(rms_db(seg[7]) > loud, "Op7 took deck B's cue: the play goes on")
    check(rms_db(seg[8]) > loud, "Op7: deck B back at its point and held — deck A alone")
    check(rms_db(seg[9]) < dead, "Op1 holds deck A too: the output dead (both held)")
    check(rms_db(seg[10]) > loud, "Op6: deck B plays from its point, deck A held")
    skip = int(0.2 * sr)
    lag, c = best_lag(seg[7][skip:], seg[10][skip:], 600.0)
    w = best_window(seg[7][skip:], seg[10][skip:], 600.0)
    print(f"       the passage past deck B's point again: best lag {lag} samples ({lag * 1000.0 / sr:.1f} ms), "
          f"correlation {c:.3f} over the whole, {w:.3f} at its best 300 ms")
    check(c > 0.5 and w > 0.95, "deck B's return is to the point it was playing past (stage 10 is stage 7 again)")
    check(rms_db(seg[11]) > loud, "Op1: deck A plays again, both")
    check(rms_db(seg[12]) > -42.0, "Op3: the pull-up sweeps, the echo takes it (the sim asserts the landing)")
    check(rms_db(seg[13]) > loud, "deck A back at its top and playing — both")
    check(rms_db(seg[14]) > loud, "the playlist opened: deck A plays its track alone")
    check(rms_db(seg[15]) > loud, "the automix off, mid-track: deck A plays on alone")
    check(rms_db(seg[16]) < dead, "deck A's track over: nothing started by itself, deck B still waits — dead")
    check(rms_db(seg[17]) > loud, "Op6: the user starts deck B — deck B alone")
    check(rms_db(seg[18]) > loud and rms_db(seg[18]) > rms_db(seg[17]) + 1.0,
          "Op1: deck A plays from its top again — the two together are louder than deck B alone")
    print("manual: all green") if ok else sys.exit("manual: FAILED")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else
         os.path.join(os.path.dirname(os.path.abspath(__file__)), "manual.txt"))
