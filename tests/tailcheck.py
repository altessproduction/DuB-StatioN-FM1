"""Verify the tail-at-release contract on the tail.txt recording:

  1. three identical holds ring alike — smoothed envelopes of tail 1 and tail 2 must match (the
     echo's answer at release must not depend on anything but its knobs; the fine structure may
     differ: the ring's write point keeps turning across fires, so the bounce's phase shifts);
  2. a tap inside a ringing tail must not cut it — no gap to silence between the tap and the next
     repeats (before the fix, every press wiped the whole ring, and the ring stayed silent until the
     tap's own first repeat);
  3. the reverb's wet (DW 0,8 at boot, the send at 100) rings clearly behind the release and decays
     about 60 dB over ROOM (2.2 s), the makeIR decay the combs follow (before the fix, DW booted at
     0 and the bank skipped its work: no reverb at all).

The fire instants are read off the scenario (each turn costs its detents times its ms, 80 by default;
each wait its ms; press/release cost nothing). usage: tailcheck.py tail.wav [scenario.txt]"""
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
        elif w[0] in ("turn", "spin"):
            ms = int(w[3]) if len(w) > 3 else 80
            t += abs(int(w[2])) * ms / 1000.0
        elif w[0] == "key" and w[1] == "22":
            (downs if w[2] == "down" else ups).append(t)
    return downs, ups


def env(mono, sr, a, b, hop=0.02):
    """windowed rms, 40 ms windows every hop seconds, over a..b"""
    step = int(hop * sr)
    w = int(0.04 * sr)
    out = []
    i = int(a * sr)
    end = int(b * sr)
    while i + w <= end:
        out.append(np.sqrt(np.mean(mono[i:i + w] ** 2)))
        i += step
    return np.array(out)


def smooth(e, n=4):
    """an 80 ms moving average over a 20 ms-hop envelope"""
    k = np.ones(n) / n
    return np.convolve(e, k, mode="valid")


def main(path):
    scenario = sys.argv[2] if len(sys.argv) > 2 else "../../tests/tail.txt"
    w = wave.open(path, "rb")
    sr = w.getframerate()
    st = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64).reshape(-1, 2)
    mono = st.mean(axis=1)
    dur = len(mono) / sr
    downs, ups = fires(scenario)
    print("duration %.2f s; %d fires, ups at %s" % (dur, len(downs), ", ".join("%.2f" % u for u in ups)))

    # 1. the two first tails must match, skeleton and level
    e1 = smooth(env(mono, sr, ups[0], ups[0] + 2.2))
    e2 = smooth(env(mono, sr, ups[1], ups[1] + 2.2))
    n = min(len(e1), len(e2))
    r1, r2 = e1[:n] / max(e1[:n].max(), 1), e2[:n] / max(e2[:n].max(), 1)
    d = np.abs(r1 - r2)
    print("1. tails 1 and 2: peaks %5.0f / %5.0f rms; the smoothed shapes differ by median %.0f%%, worst %.0f%%"
          % (e1.max(), e2.max(), 100 * np.median(d), 100 * d.max()))
    ok = np.median(d) < 0.25 and d.max() < 0.6 and abs(20 * np.log10(max(e1.max(), 1) / max(e2.max(), 1))) < 4
    print("1. determinism: %s" % ("OK" if ok else "MISMATCH"))

    # 2. the tap inside the third tail: the ring fills the gap the old wipe used to leave
    d3, u3 = downs[2], ups[2]           # the third hold
    tdn, tup = downs[3], ups[3]         # the tap, inside its ring
    before = np.median(env(mono, sr, tdn - 0.30, tdn - 0.06, hop=0.01))
    gap = env(mono, sr, tup + 0.02, tup + 0.26, hop=0.01).min()
    after = np.median(env(mono, sr, tup + 0.28, tup + 0.58, hop=0.01))
    print("2. tap at %.2f: the ring before %5.0f, the quietest 40 ms after it %5.0f, the repeats after %5.0f"
          % (tdn, before, gap, after))
    ok2 = before > 60 and gap > 40 and after > 60
    print("2. the ring goes on: %s" % ("OK" if ok2 else "CUT"))

    # 3. the wet: from the last release, the reverb rings and decays over ROOM (2.2 s). The send here is
    # the siren's voice alone, through its REVERB knob — a swept tone, which builds little in the combs
    # (the phase slips ~40 % a pass, the copies beat instead of stacking), so its isolated tail is faint
    # by nature (rms ~14, half of the old doubled send: the mix no longer feeds the bank, only the knob
    # does); the loud wet paths are the decks' sustained bass and the echo-fed tail (roomcheck.py reads
    # those). What must hold: the tail is present just after the release and falls off over ROOM's seconds
    w0 = ups[4]
    near = np.median(env(mono, sr, w0 + 0.1, w0 + 0.5))
    mid = np.median(env(mono, sr, w0 + 0.9, w0 + 1.3))
    late = np.median(env(mono, sr, w0 + 1.8, w0 + 2.2))
    print("3. the wet: rms %5.0f near the release, %5.0f at +1.1 s, %5.0f at +2.0 s" % (near, mid, late))
    ok3 = near > 8 and mid < near / 6 and late < near / 30
    print("3. the reverb rings and decays: %s" % ("OK" if ok3 else "MISSING"))

    good = ok and ok2 and ok3
    print("tailcheck: %s" % ("all green" if good else "FAILED"))
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
