#!/usr/bin/env python3
"""DuBStatioN tests: the two momentary sends (tests/sends.txt).

The last white key throws the program into the echo while held, the one before it into the reverb; released, the
send is gone and the FX ring out. Neither FX hears the program without its key — the players' path stays clean.
The scenario records five WAVs in DIR:

  sends-rev-b.wav  the reverb's reference: the burst, no send key — the bank sleeps, silence after the burst
  sends-rev-a.wav  the same with the reverb send held over the burst: the bank feeds while held, the tail rings
                   out and falls off after the release
  sends-echo-b.wav the echo's reference, the reverb off: after the burst, silence — the tape never woke
  sends-echo-a.wav the same with the echo send held: the tape repeats the burst at the echo's time, decaying
  sends-stick.wav  the echo send from deck A (01 kick.mp3 on the stick): the same repeats, stick mode

Checks: the echo's reference stays silent after the burst, and the reverb's reference too — the bank never hears
the program without its key; the sent recordings carry at least two repeats spaced at the echo's time (the
default 300 ms) and decaying; the stick's recording is silent before the kick and rings after it; the reverb's
sent tail rings while the key is held and falls off after the release.

Usage: sendscheck.py DIR"""
import os
import sys

import numpy as np
from scipy.io import wavfile

FS = 44100
WIN = 441                       # the envelope's window, 10 ms


def env_mono(path):
    sr, x = wavfile.read(path)
    assert sr == FS, f"{path}: {sr} Hz"
    m = x.astype(np.float64).mean(axis=1) / 32768.0
    n = len(m) // WIN
    e = np.sqrt((m[:n * WIN].reshape(n, WIN) ** 2).mean(axis=1))
    return m, e


def db(x):
    return 20.0 * np.log10(max(float(x), 1e-10))


def loud_stretch(e, lo_db=-35.0, from_win=50):
    """the first stretch louder than lo_db after from_win (0.5 s): (start, end) in windows. The stretch runs
    while itself or any of the next 12 windows (120 ms) is still loud — a repeat 300 ms on keeps it going."""
    on = e > 10 ** (lo_db / 20.0)
    s = next(i for i in range(from_win, len(on)) if on[i])
    t = s
    while t < len(on) - 13 and (on[t] or on[t + 1:t + 13].any()):
        t += 1
    return s, t


def peaks(e, i0, i1, floor_db):
    """the envelope's local maxima above floor_db, 150 ms apart at the least: [(window, dB)]"""
    out = []
    floor = 10 ** (floor_db / 20.0)
    for i in range(max(1, i0), min(i1, len(e) - 1)):
        if e[i] >= floor and e[i] >= e[i - 1] and e[i] >= e[i + 1]:
            if out and i - out[-1][0] < 15:
                if e[i] > out[-1][1]:
                    out[-1] = (i, e[i])
                continue
            out.append((i, e[i]))
    return [(i, db(v)) for i, v in out]


def report_repeats(pk, anchor, strict=True):
    print("  repeats: " + ", ".join(f"{(i - anchor) * WIN / FS * 1000:.0f} ms {v:.1f} dB" for i, v in pk[:6]))
    assert len(pk) >= 2, "the sent echo must carry at least two repeats"
    sp = [(pk[k + 1][0] - pk[k][0]) * WIN / FS * 1000 for k in range(min(3, len(pk) - 1))]
    assert all(180.0 <= x <= 420.0 for x in sp), f"the repeats must sit at the echo's time, got {sp}"
    if strict:                                 # the kick's own tail and its repeats interleave: the stick's
        assert all(pk[k + 1][1] <= pk[k][1] + 3.0 for k in range(len(pk) - 1)), "the repeats must decay"


def sent_repeats(e, sa, floor_db):
    """the echo's repeats after a 1.0 s source (the computer's burst, the stick's kick alike): the key was held
    over it, so they follow its end at the echo's time — the search is anchored on the source's start, not on
    its end: the repeats chain into each other and no gap marks the end"""
    return [p for p in peaks(e, sa + int(1.15 * FS / WIN), sa + int(3.4 * FS / WIN), floor_db)
            if p[1] > floor_db]


def check_reverb(d):
    _, eb = env_mono(os.path.join(d, "sends-rev-b.wav"))
    _, ea = env_mono(os.path.join(d, "sends-rev-a.wav"))
    s, _ = loud_stretch(eb)
    sa, _ = loud_stretch(ea)
    w0 = slice(s + 30, s + 80)                 # during the burst
    w1 = slice(s + 110, s + 210)               # the tail's window, 0.1 to 1.1 s after the burst's end
    w2 = slice(s + 300, s + 400)               # late, ~1.9 to 2.9 s after the key's release
    b0, a0 = db(eb[w0].mean()), db(ea[w0].mean())
    b1, a1, a2 = db(eb[w1].mean()), db(ea[w1].mean()), db(ea[w2].mean())
    print(f"reverb send: during the burst {a0 - b0:+.1f} dB, the tail {a1:.1f} dBFS, late {a2:.1f} dBFS "
          f"(the reference's tail {b1:.1f})")
    assert a0 >= b0, "the reverb send must not take the dry away"
    assert b1 < -70.0, "without the key the bank must stay asleep: silence after the burst"
    assert a1 > -75.0, "the sent tail must ring above the floor while the key is held"
    assert a2 <= a1 - 6.0 and a2 < -55.0, "the ring must fall off after the key is released"
    print("  ok reverb send: the bank sleeps without the key, rings while it is held, dies after the release")


def check_echo(d):
    _, eb = env_mono(os.path.join(d, "sends-echo-b.wav"))
    _, ea = env_mono(os.path.join(d, "sends-echo-a.wav"))
    _, t = loud_stretch(eb)
    sa, ta = loud_stretch(ea)
    q = db(eb[t + 15:t + 150].max())           # 0.15 to 1.5 s after the reference's burst
    pre = db(ea[:max(1, sa - 10)].max())
    print(f"echo send (computer): the reference's tail {q:.1f} dBFS, the sent one's before the burst {pre:.1f}")
    assert q < -70.0, "without the key the tape must stay asleep: silence after the burst"
    print("  ok echo reference: the tape stays asleep, silence after the burst")
    assert pre < -65.0, "nothing must sound before the burst: the send key alone wakes nothing"
    report_repeats(sent_repeats(ea, sa, -45.0), sa)
    print("  ok echo send: the tape answers the program and rings out after the key is released")


def check_stick(d):
    _, ea = env_mono(os.path.join(d, "sends-stick.wav"))
    s, t = loud_stretch(ea)
    pre = db(ea[:max(1, s - 10)].max())
    print(f"echo send (stick): before the kick {pre:.1f} dBFS")
    assert pre < -65.0, "the stick's part must start quiet: nothing before the kick"
    report_repeats(sent_repeats(ea, s, -55.0), s, strict=False)
    print("  ok stick mode: the deck's track answers the send like the computer's audio does")


def main(d):
    check_reverb(d)
    check_echo(d)
    check_stick(d)
    print("sends: all green")


if __name__ == "__main__":
    main(sys.argv[1])
