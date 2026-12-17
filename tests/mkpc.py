#!/usr/bin/env python3
"""DuBStatioN tests: what the computer plays through the FM-1 (tests/computer.txt).

pc_in.wav is a stereo WAV at 44.1 kHz, 16 bits: two sines at -9 dBFS each on both channels, 60 Hz (inside the ISO's
SUB band) and 3 kHz (inside its MID band), long enough for the scenario. The simulator's usb_play streams it as a
computer would over the port in COMPUTER mode (fm1.toml usb_audio_out).

send_in.wav (tests/sends.txt) is the send test's file: 1.5 s of silence, then one 1.0 s burst of 440 Hz at -9 dBFS,
then silence to the end (10 s): what the echo must repeat when a send key is held over the burst, and what must
stay silent when none is.

Usage: mkpc.py OUT_DIR        (writes OUT_DIR/pc_in.wav and OUT_DIR/send_in.wav; needs numpy and scipy)"""
import os

import numpy as np
from scipy.io import wavfile

FS = 44100
SECONDS = 30                                 # long enough for pcfx.txt's seven knob stages (about 19 s)
LEVEL = 10 ** (-9.0 / 20.0)                  # -9 dBFS each


def main(out_dir):
    t = np.arange(FS * SECONDS) / FS
    x = LEVEL * (np.sin(2 * np.pi * 60.0 * t) + np.sin(2 * np.pi * 3000.0 * t))
    pcm = np.round(x * 32767.0).astype(np.int16)
    wavfile.write(os.path.join(out_dir, "pc_in.wav"), FS, np.column_stack([pcm, pcm]))

    n = int(FS * 10.0)
    y = np.zeros(n)
    b0, b1 = int(FS * 1.5), int(FS * 2.5)    # the burst: 1.0 s, then the echo's room
    tb = np.arange(b1 - b0) / FS
    y[b0:b1] = LEVEL * np.sin(2 * np.pi * 440.0 * tb)
    y[b0:b0 + 64] *= np.linspace(0.0, 1.0, 64)   # no click at the burst's edges
    y[b1 - 64:b1] *= np.linspace(1.0, 0.0, 64)
    y[b1:b1 + 64] = 0.0
    pcm2 = np.round(y * 32767.0).astype(np.int16)
    wavfile.write(os.path.join(out_dir, "send_in.wav"), FS, np.column_stack([pcm2, pcm2]))


if __name__ == "__main__":
    main(__import__("sys").argv[1])
