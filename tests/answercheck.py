"""Verify the always-answered contract on the answer.txt recording:

the FX page is never opened and thirteen seconds of silence pass before the first fire — any
state a fire-gated echo kept was long gone — then a full hold and a short tap. After each
release the siren is quiet, and the tape's repeats must still be heard: the RMS of the answer
window (release to release + 400 ms, skipping the first 50 ms) must sit well above the floor
of the quiet that came before, and the siren itself must have sounded under each hold.

The fire instants are read off the scenario (each wait its ms). usage: answercheck.py answer.wav
[scenario.txt]"""
import sys
import wave

import numpy as np


def fires(path):
    t = 0.0
    downs, ups = [], []
    for line in open(path):
        w = line.split()
        if not w or w[0].startswith("#"):
            continue
        if w[0] == "wait":
            t += int(w[1]) / 1000.0
        elif w[0] == "key" and len(w) >= 3:
            if w[2] == "down":
                downs.append(t)
            elif w[2] == "up":
                ups.append(t)
    return downs, ups


def rms(x, a, b):
    lo, hi = int(a * 44100), min(int(b * 44100), len(x))
    if hi <= lo:
        return 0.0
    return float(np.sqrt(np.mean(x[lo:hi] ** 2)))


def main():
    wav, scen = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None
    w = wave.open(wav, "rb")
    n = w.getnframes()
    x = np.frombuffer(w.readframes(n), dtype=np.int16).astype(np.float64) / 32768.0
    x = x.reshape(-1, 2).mean(axis=1)                # the program bus, mono
    downs, ups = fires(scen)
    fails = 0
    quiet = rms(x, 2.0, 12.0)                        # the thirteen seconds' floor
    print("quiet floor rms %.6f" % quiet)
    for i, (d, u) in enumerate(zip(downs, ups)):
        held = rms(x, d + 0.02, max(u - 0.02, d + 0.05))   # short taps: a window inside the hold
        ans = rms(x, u + 0.05, u + 0.45)
        ok_h = held > 0.01                           # the siren sounded
        ok_a = ans > max(6.0 * quiet, 0.0015)        # and the tape answered after it
        print("fire %d: hold rms %.6f (ok %d), answer rms %.6f (floor %.6f, ok %d)"
              % (i + 1, held, ok_h, ans, max(6.0 * quiet, 0.0015), ok_a))
        if not (ok_h and ok_a):
            fails += 1
    print("answercheck: %s" % ("FAIL" if fails else "all fires answered"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
