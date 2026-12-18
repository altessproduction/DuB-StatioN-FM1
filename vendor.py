#!/usr/bin/env python3
"""Copies the third-party sources the DuBStatioN firmware is built from into the project.

  stick/    fm1-usb-stick's src/ (MIT): the USB mass-storage transport, the read-only FAT and its FM-1 wiring.
            Copied, with one change to fat_ro.c: a character outside ASCII in a name that is shown (an accented
            letter, a curly quote, a long dash) becomes plain ASCII, the FM-1's fonts having no accents.
  minimp3/  lieff/minimp3 (CC0): the MP3 decoder. One small change: mp3dec_decode_frame's 14 KB scratch
            structure is a static local in the pool instead of on the main stack (the FM-1's main stack is 24 KB).
            The four decoders (two players, two analyses) run one after the other in the main loop, never nested, so one
            scratch serves them all.

Usage: python3 vendor.py REF_DIR APP_DIR
  REF_DIR holds minimp3/src/minimp3.h (the clone) and fm1-usb-stick/src/ (the clone).
"""
import hashlib
import shutil
import sys
from pathlib import Path


def patch(path, old, new, count=1):
    text = path.read_text()
    if text.count(old) != count:
        raise SystemExit(f"{path.name}: expected {count} occurrence(s) of {old!r}, found {text.count(old)}")
    path.write_text(text.replace(old, new))


def main():
    ref, app = Path(sys.argv[1]), Path(sys.argv[2])
    stick_src = ref / "fm1-usb-stick" / "src"
    mp3_src = ref / "minimp3" / "src"

    stick = app / "stick"
    stick.mkdir(parents=True, exist_ok=True)
    for f in sorted(stick_src.iterdir()):
        if f.is_file() and f.suffix in (".c", ".h"):
            shutil.copyfile(f, stick / f.name)
            print(f"stick/{f.name}  {hashlib.sha256((stick / f.name).read_bytes()).hexdigest()[:12]}")

    mp3 = app / "minimp3"
    mp3.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(mp3_src / "LICENSE", mp3 / "LICENSE")
    shutil.copyfile(mp3_src / "minimp3.h", mp3 / "minimp3.h")
    h = mp3 / "minimp3.h"
    anchor = "int mp3dec_decode_frame(mp3dec_t *dec, const uint8_t *mp3, int mp3_bytes, mp3d_sample_t *pcm, mp3dec_frame_info_t *info)\n{"
    patch(h, anchor,
          "/* DuBStatioN: where mp3dec_decode_frame's scratch structure lives. The default is the stack, as upstream;\n"
          " * a firmware with a small stack defines MP3D_SCRATCH_STORAGE as a section attribute before including this\n"
          " * file (the decoders must then run one at a time, never nested). */\n"
          "#ifndef MP3D_SCRATCH_STORAGE\n#define MP3D_SCRATCH_STORAGE\n#endif\n\n" + anchor)
    patch(h, "    mp3dec_scratch_t scratch;\n    memset(scratch.ist_pos, 0, sizeof(scratch.ist_pos));",
          "    static MP3D_SCRATCH_STORAGE mp3dec_scratch_t scratch;\n    memset(scratch.ist_pos, 0, sizeof(scratch.ist_pos));")
    print(f"minimp3/minimp3.h  {hashlib.sha256(h.read_bytes()).hexdigest()[:12]} (patched: scratch storage)")

    # fat_ro.c, one change: a character outside ASCII in a name that is shown (a French accented letter, a curly
    # quote, a dash) becomes plain ASCII instead of '?', the FM-1's fonts having no accents. Names that are matched
    # (fs->exact) are folded as before.
    fr = stick / "fat_ro.c"
    fold = (
        "/* DuBStatioN (fm1-automix's vendor.py): a character outside ASCII in a name that is shown. Latin letters with\n"
        " * their accents, and the common marks of punctuation, as plain ASCII; anything else '?'. */\n"
        "static char fat_fold_ascii(uint16_t ch)\n"
        "{\n"
        "    static const char U1[] = \"AAAAAAACEEEEIIIIDNOOOOOO\", U2[] = \"OUUUUY?\";\n"
        "    int lower = ch >= 0xE0u && ch <= 0xFFu && ch != 0xF7u;\n"
        "    if (lower)\n"
        "        ch -= 0x20u;\n"
        "    if (ch >= 0xC0u && ch <= 0xD6u)\n"
        "        return (char)(U1[ch - 0xC0u] + (lower ? 32 : 0));\n"
        "    if (ch >= 0xD8u && ch <= 0xDEu)\n"
        "        return (char)(U2[ch - 0xD8u] + (lower ? 32 : 0));\n"
        "    if (ch == 0xDFu) return lower ? 's' : 'S';\n"
        "    if (ch == 0xFFu) return lower ? 'y' : 'Y';\n"
        "    if (ch == 0x152u || ch == 0x153u) return lower ? 'e' : 'E';\n"
        "    if (ch == 0x2018u || ch == 0x2019u || ch == 0x201Bu || ch == 0x2032u) return '\\'';\n"
        "    if (ch == 0x201Cu || ch == 0x201Du || ch == 0x201Fu || ch == 0x2033u) return '\"';\n"
        "    if ((ch >= 0x2010u && ch <= 0x2014u) || ch == 0x2212u) return '-';\n"
        "    return '?';\n"
        "}\n\n")
    anchor = "/* Assemble a UTF-16LE long-name entry into d->lfn at slot (seq-1)*13. */\n"
    patch(fr, anchor, fold + anchor)
    patch(fr, ": d->fs->exact ? FAT_FOLD_EXACT(ch) : '?';", ": d->fs->exact ? FAT_FOLD_EXACT(ch) : fat_fold_ascii(ch);")
    print(f"stick/fat_ro.c  {hashlib.sha256(fr.read_bytes()).hexdigest()[:12]} (patched: accented names as ASCII)")


if __name__ == "__main__":
    main()
