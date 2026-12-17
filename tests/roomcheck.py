"""Verify the ROOM fix on the roomfix.txt recording (the reverb's damped combs normalized):

  1. no railing: with ROOM at its 8 s stop and the siren firing at its defaults, the output must stay
     clear of the shaper's asymptote — before the fix the wet ran at 1/(1-g) a comb (x45 a comb, four
     summing) and the whole mix sat on the rail for ROOM seconds after each fire;
  2. the wet rings and decays: the reverb's return is heard after the release and falls off over
     ROOM's seconds (the ring lasts ROOM, the (1-g) scale only pins the level);
  3. the echo is heard: the repeats land over the first ~0.6 s after the release (the echo's time is
     300 ms) and carry real level beside the reverb's return — the early window must clearly pass the
     late one, which is the reverb alone (before the fix the echo drowned under the wet's mush).

usage: roomcheck.py roomfix.wav [scenario.txt]"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tailcheck import env, fires                                    # noqa: E402

FULL = 32767.0
RAIL = 32200                                                        # 0.98 of full scale: the asymptote's floor


def main(path):
    scenario = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "roomfix.txt")
    w = wave.open(path, "rb")
    sr = w.getframerate()
    st = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64).reshape(-1, 2)
    mono = st.mean(axis=1)
    downs, ups = fires(scenario)
    print("duration %.2f s; %d fires, releases at %s" % (len(mono) / sr, len(downs), ", ".join("%.2f" % u for u in ups)))

    # 1. the rail: how much of the recording sits at the shaper's asymptote
    hot = np.sum(np.abs(mono) >= RAIL)
    peak = np.abs(mono).max()
    ok1 = hot < 0.001 * len(mono) and peak < 0.995 * FULL
    print("1. the rail: %d frames at or past %d (%.3f %%), the peak %.0f of %.0f — %s"
          % (hot, RAIL, 100.0 * hot / len(mono), peak, FULL, "OK" if ok1 else "SATURATED"))

    # 2. the wet rings after the last release and falls off over ROOM's seconds. The last release,
    #    not the first: five quiet seconds follow it, while the later fires' wet still rings through
    #    any window after an earlier one (the reverb's ring lasts ROOM, eight seconds here)
    w0 = ups[-1]
    near = np.median(env(mono, sr, w0 + 0.15, w0 + 0.55))
    late = np.median(env(mono, sr, w0 + 4.0, w0 + 4.8))
    ok2 = near > 100 and late < near / 4
    print("2. the wet: rms %5.0f just after the release, %5.0f at +4.4 s — %s"
          % (near, late, "OK" if ok2 else ("MISSING" if near <= 100 else "NO DECAY")))

    # 3. the echo's repeats beside the reverb: the early window carries them, the late one is the wet alone
    early = np.median(env(mono, sr, w0 + 0.25, w0 + 0.65))
    ok3 = early > 60 and early > late * 2
    print("3. the echo: rms %5.0f over its first repeats (0.25-0.65 s), %5.0f where only the wet rings — %s"
          % (early, late, "OK" if ok3 else "DROWNED"))

    good = ok1 and ok2 and ok3
    print("roomcheck: %s" % ("all green" if good else "FAILED"))
    return 0 if good else 1


if __name__ == "__main__":
    import wave
    sys.exit(main(sys.argv[1]))
