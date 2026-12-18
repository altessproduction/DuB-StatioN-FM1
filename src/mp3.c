/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: reading an MP3 file from the stick. A stream is a small staging buffer filled by whole sectors from the
 * file's cluster chain (the stick's largest transfer is 16 sectors); minimp3 decodes from it a frame at a time.
 * Both streams of a deck (the one that plays, the one that counts the beats) start at the same byte and number
 * their frames the same way, so a beat found by the analysis is a frame the player can start from.
 * Main loop only. */

static int mp3_frame_raw(mp3src_t *s, mp3dec_t *dec, mp3d_sample_t *pcm, mp3frm_t *f, mp3dec_frame_info_t *fi);

/* more of the file into the staging buffer; 1 = bytes came, 0 = nothing to add (full, or the end), -1 = a read error */
static int mp3src_fill(mp3src_t *s)
{
    uint32_t n;
    int r;
    if (s->err)
        return 0;
    if (s->pos) {                                   /* drop what is decoded: the buffer fills from its start */
        ax_move(s->buf, s->buf + s->pos, s->len - s->pos);
        s->len -= s->pos;
        s->pos = 0;
    }
    if (s->eof || s->end <= s->off) {
        s->eof = 1;                                 /* nothing more to ask for: an empty stream ends here, or the caller
                                                     * would come back for more forever */
        return 0;
    }
    if (!s->len && (s->off & 511u)) {               /* the audio starts anywhere (after a tag): line the stream up */
        n = 512u - (s->off & 511u);
        if (n > s->end - s->off)
            n = s->end - s->off;
    } else {
        n = (MP3_STAGE - s->len) & ~511u;           /* whole sectors, one transfer */
        if (!n)
            return 0;
        if (n > s->end - s->off)
            n = s->end - s->off;
    }
    r = fat_read_h(&stk.fat, s->cluster, s->size, s->off, s->buf + s->len, n, &s->hint);
    if (r <= 0) {
        if (r < 0)
            s->err = 1;
        else
            s->eof = 1;                             /* the FAT gives the file no more: its end */
        return r < 0 ? -1 : 0;
    }
    s->len += (uint32_t)r;
    s->off += (uint32_t)r;
    stk_reads++;
    stk_bytes += (uint32_t)r;
    if (s->off >= s->end || (uint32_t)r < n)
        s->eof = 1;
    return 1;
}

/* start again from a byte of the file (a frame's first byte, as the analysis noted it) */
static void mp3_seek(mp3src_t *s, uint32_t off, mp3dec_t *dec)
{
    s->off = off;
    s->len = s->pos = 0;
    s->eof = s->err = 0;
    s->hint.idx = s->hint.clus = 0;
    mp3dec_init(dec);
}

/* one MPEG frame; pcm gets 1152 samples a channel (a frame whose data the decoder cannot borrow from the one before
 * it is silence); 1 = a frame, 0 = the end, -1 = a read error */
static int mp3_frame_raw(mp3src_t *s, mp3dec_t *dec, mp3d_sample_t *pcm, mp3frm_t *f, mp3dec_frame_info_t *fi)
{
    for (;;) {
        int n;
        if (s->err)
            return -1;
        if (!s->eof && s->len - s->pos < MP3_NEED) {
            if (mp3src_fill(s) < 0)
                return -1;
            continue;
        }
        if (s->pos >= s->len)
            return 0;
        memset(pcm, 0, MP3_SAMPLES * 2u * sizeof(mp3d_sample_t));
        n = mp3dec_decode_frame(dec, s->buf + s->pos, (int)(s->len - s->pos), pcm, fi);
        f->off = s->off - s->len + s->pos + (uint32_t)fi->frame_offset;
        s->pos += (uint32_t)fi->frame_bytes;
        if (n > 0 && fi->layer == 3) {
            f->n = (uint16_t)n;
            f->hz = (uint16_t)fi->hz;
            f->ch = (uint8_t)fi->channels;
            f->layer = 3;
            f->kbps = (uint8_t)fi->bitrate_kbps;
            return 1;
        }
        if (fi->frame_bytes == 0) {
            if (!s->eof && s->len - s->pos < MP3_NEED)
                continue;                            /* the header is there, its data not yet */
            return 0;                                /* a frame cut by the end of the file */
        }
        /* junk, a broken frame, or a layer the decks do not play: over it, the next one */
    }
}

static int mp3_frame(mp3src_t *s, mp3dec_t *dec, mp3d_sample_t *pcm, mp3frm_t *f)
{
    mp3dec_frame_info_t fi;
    return mp3_frame_raw(s, dec, pcm, f, &fi);
}

/* ---------------------------------------------------------------- tags --- */

/* text as ASCII: the fonts have no accents, so a letter keeps its base and its case (fat_fold_ascii) */
static void mp3_text(char *dst, uint32_t max, const uint8_t *p, uint32_t n)
{
    uint8_t enc = n ? p[0] : 0;
    uint32_t o = 0;
    int be = 0;
    if (n)
        n--;
    p++;
    if (enc == 1 && n >= 2u && ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF))) {
        be = p[0] == 0xFE;
        p += 2;
        n -= 2u;
    } else if (enc == 2) {
        be = 1;
    }
    while (n && o + 1u < max) {
        uint32_t cp = 0;
        char c;
        if (enc == 0) {
            cp = *p++;
            n--;
        } else if (enc == 3) {
            uint32_t k = 0;
            if (*p < 0x80u) {
                cp = *p++;
                k = 1;
            } else if ((p[0] & 0xE0u) == 0xC0u && n >= 2u && (p[1] & 0xC0u) == 0x80u) {
                cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
                k = 2;
            } else if ((p[0] & 0xF0u) == 0xE0u && n >= 3u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
                cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
                k = 3;
            } else if ((p[0] & 0xF8u) == 0xF0u && n >= 4u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u &&
                       (p[3] & 0xC0u) == 0x80u) {
                cp = 0x3Fu;                          /* beyond the planes the fonts know: one unknown character */
                k = 4;
            } else {
                cp = *p++;                          /* a stray byte: as it is */
                k = 0;
            }
            if (k)
                p += k;
            n -= k ? k : 1;
        } else {
            if (n < 2u)
                break;
            cp = be ? ((uint32_t)p[0] << 8) | p[1] : p[0] | ((uint32_t)p[1] << 8);
            p += 2;
            n -= 2u;
            if (cp >= 0xD800u && cp < 0xDC00u && n >= 2u) {     /* a pair: one character past the basic plane */
                uint32_t lo = be ? ((uint32_t)p[0] << 8) | p[1] : p[0] | ((uint32_t)p[1] << 8);
                if (lo >= 0xDC00u && lo < 0xE000u) {
                    cp = 0x3Fu;
                    p += 2;
                    n -= 2u;
                }
            }
        }
        if (!cp)
            break;
        c = cp < 0x80u ? (char)cp : fat_fold_ascii((uint16_t)cp);
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
        dst[o++] = c;
    }
    dst[o] = 0;
    while (o && (dst[o - 1u] == ' ' || (unsigned char)dst[o - 1u] < 0x20u))
        dst[--o] = 0;
    {
        uint32_t k = 0;
        while (dst[k] == ' ')
            k++;
        if (k) {
            ax_move(dst, dst + k, o - k + 1u);       /* with the final 0 */
            o -= k;
        }
    }
    (void)o;
}

static const uint8_t *mp3_syncsafe(const uint8_t *p, uint32_t *v)
{
    *v = ((uint32_t)(p[0] & 0x7Fu) << 21) | ((uint32_t)(p[1] & 0x7Fu) << 14) | ((uint32_t)(p[2] & 0x7Fu) << 7) | (p[3] & 0x7Fu);
    return p + 4;
}

/* "128.00", "95" -> tenths; 0 when the text is not a tempo */
static uint16_t mp3_bpm10(const char *s)
{
    uint32_t v = 0, t = 0, any = 0;
    while (*s == ' ')
        s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
        any = 1;
        if (v > 100000u)
            v = 100000u;
    }
    if (*s == '.' || *s == ',') {
        s++;
        if (*s >= '0' && *s <= '9')
            t = (uint32_t)(*s - '0');
    }
    v = v * 10u + t;
    if (!any || v < 300u || v > 3000u)
        return 0;
    return (uint16_t)v;
}

/* open a file: its ID3v2 tag (title, artist, TBPM), an ID3v1 tag at its end (left out of the audio), and where the
 * audio starts. 0, or -1 when the stick could not be read. The stream is positioned at the audio's first byte. */
static int mp3_open(mp3src_t *s, uint32_t cluster, uint32_t size, uint8_t *buf, mp3info_t *info)
{
    uint32_t tag = 0, ver = 0, flags = 0, body = 0;
    memset(s, 0, sizeof *s);
    memset(info, 0, sizeof *info);
    s->cluster = cluster;
    s->size = size;
    s->end = size;
    s->buf = buf;
    if (size >= 512u + 128u) {
        uint8_t tail[512];
        fat_hint h;
        h.idx = h.clus = 0;
        if (fat_read_h(&stk.fat, cluster, size, size - 512u, tail, 512u, &h) == 512 &&
            !memcmp(tail + 384, "TAG", 3)) {
            s->end = size - 128u;
            mp3_text(info->title, sizeof info->title, tail + 387u, 30u);
            mp3_text(info->artist, sizeof info->artist, tail + 417u, 30u);
        }
    }
    if (mp3src_fill(s) < 0 && !s->len)
        return -1;
    if (s->len >= 10u && !memcmp(s->buf, "ID3", 3) && s->buf[3] != 0xFF && s->buf[4] != 0xFF) {
        uint32_t p, lim;
        ver = s->buf[3];
        flags = s->buf[5];
        body = 10u + (((uint32_t)(s->buf[6] & 0x7Fu) << 21) | ((uint32_t)(s->buf[7] & 0x7Fu) << 14) |
                      ((uint32_t)(s->buf[8] & 0x7Fu) << 7) | (s->buf[9] & 0x7Fu));
        tag = body + ((ver >= 4u && (flags & 0x10u)) ? 10u : 0u);     /* a footer (v2.4) */
        p = 10u;
        lim = body;
        if (lim > s->len)
            lim = s->len;
        if ((flags & 0x40u) && ver >= 3u && p + 4u <= lim) {     /* an extended header: over it */
            uint32_t es;
            if (ver >= 4u)
                mp3_syncsafe(s->buf + p, &es);     /* v2.4 counts the whole extended header */
            else
                es = 4u + (((uint32_t)s->buf[p] << 24) | ((uint32_t)s->buf[p + 1] << 16) |
                           ((uint32_t)s->buf[p + 2] << 8) | s->buf[p + 3]);
            p += es;
        }
        while (p + (ver <= 2u ? 6u : 10u) <= lim) {
            const uint8_t *id = s->buf + p;
            uint32_t fsz, hd = ver <= 2u ? 6u : 10u;
            if (!id[0])
                break;                               /* padding */
            if (ver <= 2u)
                fsz = ((uint32_t)id[3] << 16) | ((uint32_t)id[4] << 8) | id[5];
            else if (ver >= 4u)
                mp3_syncsafe(id + 4, &fsz);
            else
                fsz = ((uint32_t)id[4] << 24) | ((uint32_t)id[5] << 16) | ((uint32_t)id[6] << 8) | id[7];
            if (fsz > lim - p - hd)
                fsz = lim - p - hd;
            if (ver <= 2u) {
                if (!memcmp(id, "TT2", 3))
                    mp3_text(info->title, sizeof info->title, id + 6, fsz);
                else if (!memcmp(id, "TP1", 3))
                    mp3_text(info->artist, sizeof info->artist, id + 6, fsz);
            } else if (id[0] == 'T') {
                const uint8_t *tx = id + hd;
                uint32_t tn = fsz;
                if (ver >= 4u && (id[9] & 0x01u) && tn >= 4u) {     /* a data length indicator, then the text */
                    tx += 4;
                    tn -= 4u;
                }
                if (id[1] & 0xC0u)
                    tn = 0;                          /* compressed or encrypted: not shown */
                if (!memcmp(id, "TIT2", 4))
                    mp3_text(info->title, sizeof info->title, tx, tn);
                else if (!memcmp(id, "TPE1", 4))
                    mp3_text(info->artist, sizeof info->artist, tx, tn);
                else if (!memcmp(id, "TBPM", 4)) {
                    char t[16];
                    mp3_text(t, sizeof t, tx, tn);
                    info->bpm10 = mp3_bpm10(t);
                }
            }
            p += hd + fsz;
        }
        s->tag_end = tag;
        s->off = tag;
        s->len = s->pos = 0;
        s->eof = 0;
        if (tag >= size) {
            s->eof = 1;
            return 0;
        }
        mp3src_fill(s);
    }
    return 0;
}

/* the first frame: the stream's sample rate, and its length (the frames the Xing header counts, else one from the
 * size and the first frame's bitrate). 1 = a frame, 0 = no MPEG audio layer III frame, -1 = a read error */
static int mp3_first(mp3src_t *s, mp3dec_t *dec, mp3d_sample_t *pcm, mp3frm_t *f, mp3info_t *info)
{
    mp3dec_frame_info_t fi;
    const uint8_t *h;
    uint32_t samples, kbps, fb;
    int r = mp3_frame_raw(s, dec, pcm, f, &fi);
    if (r <= 0)
        return r;
    h = s->buf + (s->pos - (uint32_t)fi.frame_bytes) + (uint32_t)fi.frame_offset;
    info->hz = f->hz;
    info->stereo = f->ch == 2u;
    samples = ((h[1] >> 3) & 3u) == 3u ? 1152u : 576u;
    {
        uint32_t xo = ((h[1] >> 3) & 3u) == 3u ? (f->ch == 1u ? 17u : 32u) : (f->ch == 1u ? 9u : 17u);
        if ((uint32_t)fi.frame_bytes - (uint32_t)fi.frame_offset > xo + 12u &&
            (!memcmp(h + xo, "Xing", 4) || !memcmp(h + xo, "Info", 4))) {
            uint32_t fl = ((uint32_t)h[xo + 4] << 24) | ((uint32_t)h[xo + 5] << 16) | ((uint32_t)h[xo + 6] << 8) | h[xo + 7];
            uint32_t fr = ((uint32_t)h[xo + 8] << 24) | ((uint32_t)h[xo + 9] << 16) | ((uint32_t)h[xo + 10] << 8) | h[xo + 11];
            if ((fl & 1u) && fr)
                info->est_frames = fr * MP3_SAMPLES;
        }
    }
    if (!info->est_frames) {
        kbps = (uint32_t)f->kbps * 1000u;
        if (!kbps)
            kbps = 128000u;                          /* a free-format frame: a guess */
        fb = samples * kbps / 8u / f->hz + (h[2] & 0x02u ? 1u : 0u);
        if (s->end > f->off)
            info->est_frames = (s->end - f->off) / fb * MP3_SAMPLES;
    }
    return 1;
}
