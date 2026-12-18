#!/usr/bin/env python3
"""Build a FAT16 USB-stick image with the test tracks: folders, an M3U, long names, one accented.

Usage: mkimg.py OUT_DIR     (reads OUT_DIR/*.mp3, writes OUT_DIR/stick16.img)
"""
import os
import struct
import sys

OUT = sys.argv[1] if len(sys.argv) > 1 else "."
IMG = os.path.join(OUT, "stick16.img")

SECT = 512
N_SECT = 16384                       # 8 MiB
RESERVED = 1
NFAT = 2
FAT_SECT = 64
ROOT_ENT = 512
ROOT_SECT = ROOT_ENT * 32 // SECT    # 32
DATA0 = RESERVED + NFAT * FAT_SECT + ROOT_SECT
NEXT_FREE = 2

DIR_BUF = {}                         # a folder's not yet written bytes: cluster -> bytearray


def alloc(data):
    """Write the bytes as chained 1-sector clusters; return (first cluster, size)."""
    global NEXT_FREE
    first = NEXT_FREE
    n = (len(data) + SECT - 1) // SECT
    if first + n - 2 >= N_SECT - DATA0:
        raise SystemExit("mkimg: the image is full")
    for k in range(n):
        c = NEXT_FREE
        NEXT_FREE += 1
        chunk = data[k * SECT: (k + 1) * SECT]
        IMG_DATA[(DATA0 + c - 2) * SECT: (DATA0 + c - 1) * SECT] = chunk.ljust(SECT, b"\x00")
        nxt = c + 1 if k + 1 < n else 0xFFFF
        for f in range(NFAT):
            struct.pack_into("<H", IMG_DATA, RESERVED * SECT + c * 2 + f * FAT_SECT * SECT, nxt)
    return first, len(data)


def alloc_dir():
    c, _ = alloc(b"\x00" * SECT)
    return c


def cksum(short):
    c = 0
    for b in short:
        c = (((c & 1) << 7) + (c >> 1) + b) & 0xFF
    return c


def entry(short, ext, attr, cluster, size):
    e = bytearray(32)
    e[0:8] = short[:8].ljust(8)
    e[8:11] = ext[:3].ljust(3)
    e[11] = attr
    e[26] = cluster & 0xFF
    e[27] = (cluster >> 8) & 0xFF
    struct.pack_into("<I", e, 28, size)
    return bytes(e)


def add_dir_bytes(cluster, parent, items):
    """A folder's sector: ".", "..", then its entries (an LFN part before its 8.3 one)."""
    b = bytearray()
    b += entry(b".          ", b"", 0x10, cluster, 0)
    b += entry(b"..         ", b"", 0x10, parent, 0)
    for name, alias, attr, c, s in items:
        short, ext = alias.encode().ljust(8), alias.partition(".")[2].encode().ljust(3)[:3] if "." in alias else b"   "
        if attr == 0x10:
            short, ext = alias.encode().ljust(11)[:11], b""
        if " " in name or name != name.upper() or (attr != 0x10 and "." in name and
                                                   name.partition(".")[0].upper() + "." + name.rpartition(".")[2].upper() != alias):
            u = name.encode("utf-16-le") + b"\x00\x00"
            ck = cksum(short + ext if attr != 0x10 else alias.encode().ljust(11))
            parts = [u[i * 26: i * 26 + 26] for i in range((len(u) + 25) // 26)]
            for k in range(len(parts)):            # the physical slots, first to last: the slot with the
                seq = len(parts) - k               # 0x40 mark holds the name's last part, the next the one before
                p = parts[seq - 1].ljust(26, b"\xff")
                le = bytearray(32)
                le[0] = seq | (0x40 if k == 0 else 0)
                le[1:11] = p[0:10]                 # the name's characters: five, then six, then two (the LFN's own
                le[11] = 0x0F                      # layout: 1..10, 14..25, 28..31)
                le[12] = ck
                le[13] = 0x00
                le[14:26] = p[10:22]
                le[26] = 0x00
                le[27] = 0x00
                le[28:32] = p[22:26]
                b += bytes(le)
        b += entry(short, ext, attr, c, s)
    DIR_BUF[cluster] = bytes(b.ljust(SECT, b"\x00"))


def main():
    global IMG_DATA
    IMG_DATA = bytearray(N_SECT * SECT)
    b = bytearray(SECT)
    b[0:3] = b"\xeb\x3c\x90"
    b[3:11] = b"DuBStatioN "
    struct.pack_into("<H", b, 11, SECT)
    b[13] = 1
    struct.pack_into("<H", b, 14, RESERVED)
    b[16] = NFAT
    struct.pack_into("<H", b, 17, ROOT_ENT)
    struct.pack_into("<H", b, 19, N_SECT)
    b[21] = 0xF8
    struct.pack_into("<H", b, 22, FAT_SECT)
    struct.pack_into("<H", b, 24, 32)
    struct.pack_into("<H", b, 26, 8)
    b[36] = 0x80
    b[38] = 0x28
    struct.pack_into("<I", b, 39, 0x41554D31)
    b[43:54] = b"DuBStatioN    "
    b[54:62] = b"FAT16   "
    b[510:512] = b"\x55\xaa"
    IMG_DATA[0:SECT] = bytes(b)
    for f in range(NFAT):
        struct.pack_into("<I", IMG_DATA, RESERVED * SECT + f * FAT_SECT * SECT, 0xF8FFFF0F)
    root_lba = RESERVED + NFAT * FAT_SECT

    files = {n: open(os.path.join(OUT, n), "rb").read() for n in os.listdir(OUT) if n.lower().endswith(".mp3")}
    order = ["01 - Soiree A.mp3", "02 - Soiree B.mp3", "03 - Soiree C.mp3",
             "04 - Lente.mp3", "05 - Rapide.mp3"]
    soiree = [(n, a, 0x20, *alloc(files[n])) for n, a in
              zip(order[:3], ("TRK01.MP3", "TRK02.MP3", "TRK03.MP3"))]
    soiree.append(("Été Rapide.mp3", "TRK04.MP3", 0x20, *alloc(files[order[4]])))
    classe = [(n, a, 0x20, *alloc(files[n])) for n, a in
              zip(order[3:], ("TRK05.MP3", "TRK06.MP3"))]

    m3u = ("MUSIQUE/SOIREE/01 - Soiree A.mp3\n"
           "MUSIQUE\\SOIREE\\02 - Soiree B.mp3\n"
           "MUSIQUE/SOIREE/03 - Soiree C.mp3\n"
           "MUSIQUE/CLASSE/04 - Lente.mp3\n"
           "MUSIQUE/CLASSE/05 - Rapide.mp3\n").encode()
    c_m3u, s_m3u = alloc(m3u)

    c_mus, c_soi, c_cla = alloc_dir(), alloc_dir(), alloc_dir()
    add_dir_bytes(c_soi, c_mus, soiree)
    add_dir_bytes(c_cla, c_mus, classe)
    add_dir_bytes(c_mus, 0, [("SOIREE", "SOIREE", 0x10, c_soi, 0),
                             ("CLASSE", "CLASSE", 0x10, c_cla, 0)])

    # the sample pads: a SAMPLES folder at the root, the pad's number first in each name (long names, spaces)
    sdir = os.path.join(OUT, "samples")
    root_extra = []
    if os.path.isdir(sdir):
        snames = sorted(n for n in os.listdir(sdir) if n.lower().endswith(".mp3"))
        c_sam = alloc_dir()
        items = []
        for k, n in enumerate(snames):
            stem = n.rpartition(".")[0].upper().replace(" ", "_")[:8] or "SMP%d" % (k + 1)
            items.append((n, stem + ".MP3", 0x20, *alloc(open(os.path.join(sdir, n), "rb").read())))
        add_dir_bytes(c_sam, 0, items)
        root_extra = [("SAMPLES   ", "", 0x10, c_sam, 0)]
        print("samples:", ", ".join(snames))
    for c, b in DIR_BUF.items():
        IMG_DATA[(DATA0 + c - 2) * SECT: (DATA0 + c - 1) * SECT] = b

    root = bytearray()
    root += entry(b"DuBStatioN    ", b"", 0x08, 0, 0)
    root += entry(b"MUSIQUE   ", b"", 0x10, c_mus, 0)
    root += entry(b"PLAYLIST", b"M3U", 0x20, c_m3u, s_m3u)
    for name, _, attr, c, s in root_extra:
        root += entry(name.encode(), b"", attr, c, s)
    IMG_DATA[root_lba * SECT: root_lba * SECT + len(root)] = bytes(root)

    with open(IMG, "wb") as f:
        f.write(bytes(IMG_DATA))
    print(IMG, N_SECT * SECT, "bytes,", NEXT_FREE - 2, "clusters used")


if __name__ == "__main__":
    main()
