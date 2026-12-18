/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the sample pads (what they share and how they work — see sample.h).
 * Main loop except sample_render. */

static const uint8_t PAD_KEY[NPADS] = PLAT_WHITE_KEYS;   /* pad i = the i-th white key, left to right */

typedef struct {
    uint32_t cluster, size;            /* the file, as its directory entry gives them */
    uint32_t end, tag;                 /* the audio's last byte (an ID3v1 left out), and its first (past the tag) */
    uint8_t loaded;
} spad_t;

typedef struct {
    mp3src_t src;
    mp3dec_t dec;
    uint8_t stage[MP3_STAGE];          /* the file's staging buffer */
    int16_t ring[SV_RING][2];          /* the decoded audio, two MPEG-1 frames */
    uint32_t wr, rd;                   /* published / consumed frames, free-running (the ring reads masked) */
    uint32_t started_ms;               /* the steal order, and nothing else */
    float frac;                        /* the read's fractional carry across blocks */
    uint16_t hz;
    uint8_t ch, pad, active, eof, err;
} sampv_t;

static spad_t sp[NPADS] PLAT_POOL;     /* the pads' files (the .bss's 98 KiB are full: what the pads keep lives in
                                        * the pool, zeroed at boot as .bss is) */
static sampv_t sv[N_SV] PLAT_POOL;     /* the voices: 26 KiB each, in the pool (the packed layout anchors it at
                                        * 0x01C20000, and .bss's own 98 KiB have no room) — zeroed at boot, as .bss */
static uint8_t ss_state, ss_count;     /* the scan: its state (below), the pads that got a file */
static fat_dir ss_dir PLAT_POOL;       /* the listing in progress (600 bytes: not on the stack) */
static fat_dirent ss_e PLAT_POOL;
static mp3src_t ss_src PLAT_POOL;      /* the file being opened for its tags */
static mp3info_t ss_info PLAT_POOL;
static uint8_t ss_stage[MP3_STAGE] PLAT_POOL;

enum { SS_OFF, SS_OPEN, SS_SCAN, SS_DONE };

static const char *SP_TAIL = ".mp3";

/* the pad a name's leading digits name (1..16), 0 none: "01".."16", "1".."9", "07 clap.mp3" */
static int sp_num(const char *name)
{
    int v = 0, any = 0;
    while (*name == '0')
        name++;
    while (*name >= '0' && *name <= '9') {
        v = v * 10 + (*name - '0');
        any = 1;
        name++;
        if (v > NPADS)
            return 0;
    }
    return any && v <= NPADS ? v : 0;
}

static uint8_t sample_loaded(uint32_t pad) { return pad < NPADS && sp[pad].loaded; }

static uint8_t sample_playing(uint32_t pad)
{
    uint32_t i;
    for (i = 0; i < N_SV; i++)
        if (sv[i].active && sv[i].pad == pad)
            return 1;
    return 0;
}

static uint32_t sample_playing_bits(void)
{
    uint32_t i, bits = 0;
    for (i = 0; i < N_SV; i++)
        if (sv[i].active)
            bits |= 1u << sv[i].pad;
    return bits;
}

static uint8_t sample_count(void) { return ss_count; }
static uint8_t sample_done(void) { return ss_state == SS_DONE; }

/* the scan: it lists /SAMPLES (0 when there is none: no pads, no fuss), and opens each MP3 whose name carries a
 * pad's number, the first one winning that pad. One file a pass: its tags cost two reads */
static void sample_scan_step(void)
{
    if (ss_state == SS_OFF || ss_state == SS_DONE)
        return;
    if (!stick_ready()) {
        ss_state = SS_OFF;
        return;
    }
    if (ss_state == SS_OPEN) {
        ss_state = fat_dir_open(&stk.fat, &ss_dir, "/SAMPLES") == 0 ? SS_SCAN : SS_DONE;
        return;
    }
    for (;;) {
        int r = fat_dir_next(&ss_dir, &ss_e);
        if (r < 0) {                               /* the stick stopped reading: over */
            ss_state = SS_DONE;
            return;
        }
        if (r == 0) {
            ss_state = SS_DONE;
            return;
        }
        if (ss_e.attr & 0x10u)
            continue;                              /* a folder inside */
        if (!ax_ends(ss_e.name, SP_TAIL))
            continue;
        {
            int p = sp_num(ss_e.name);
            if (p && !sp[p - 1].loaded) {
                if (mp3_open(&ss_src, ss_e.cluster, ss_e.size, ss_stage, &ss_info) == 0 && ss_src.off < ss_src.end) {
                    sp[p - 1].cluster = ss_e.cluster;
                    sp[p - 1].size = ss_e.size;
                    sp[p - 1].end = ss_src.end;
                    sp[p - 1].tag = ss_src.off;
                    sp[p - 1].loaded = 1;
                    ss_count++;
                }
                return;                            /* this pass paid for one file's reads */
            }
        }
    }
}

/* a voice decodes the file's next frame into the ring, published whole before its count moves (the decks' rule: the
 * render never reads a half-written frame). The decoded frame goes through the shared ax_pcm, as the decks' own */
static void sv_decode(sampv_t *v)
{
    mp3frm_t f;
    mp3d_sample_t *pcm = ax_pcm;
    uint32_t n, at, n1, lk;
    int r;
    r = mp3_frame(&v->src, &v->dec, pcm, &f);
    if (r <= 0) {
        v->eof = 1;
        v->err = r < 0;
        return;
    }
    n = f.n;                                       /* 1152 (MPEG-1) or 576 (MPEG-2/2.5) */
    if (!v->hz) {
        v->hz = f.hz;
        v->ch = f.ch;
    }
    at = v->wr & (SV_RING - 1u);
    n1 = SV_RING - at;
    if (n1 > n)
        n1 = n;
    lk = plat_lock();
    if (v->ch == 2u) {
        memcpy(&v->ring[at][0], pcm, n1 * 2u * sizeof(int16_t));
        if (n1 < n)
            memcpy(&v->ring[0][0], pcm + n1 * 2u, (n - n1) * 2u * sizeof(int16_t));
    } else {
        uint32_t i, x = 0;
        for (i = 0; i < n; i++, x += 2u) {         /* a mono file: the one channel to both */
            uint32_t p = (at + i) & (SV_RING - 1u);
            v->ring[p][0] = pcm[x];
            v->ring[p][1] = pcm[x];
        }
    }
    RING_PUBLISH();
    v->wr += n;
    plat_unlock(lk);
}

/* each voice keeps one to two frames published (the deck's ring rule at a frame's granularity); a decode a voice a
 * pass, so a pass never pays four frames at once */
static void sample_voices_step(void)
{
    uint32_t i;
    if (ss_state == SS_OFF)
        return;
    for (i = 0; i < N_SV; i++) {
        sampv_t *v = &sv[i];
        if (!v->active || v->eof)
            continue;
        if ((int32_t)(v->wr - v->rd) > (int32_t)(SV_RING - MP3_SAMPLES))
            continue;                              /* the ring's next frame has nowhere whole to go yet */
        sv_decode(v);
        AX_STALL(AM_MP3_US);
    }
}

/* a press: a free voice, or the oldest playing one (a fifth sound takes the first voice that started). The reset
 * holds plat_lock: the render reads a voice's counters whole, never mid-steal */
static void sample_hit(uint32_t pad)
{
    sampv_t *v = 0, *old = 0;
    uint32_t i, lk;
    if (pad >= NPADS || !sp[pad].loaded)
        return;
    for (i = 0; i < N_SV; i++) {
        if (!sv[i].active) {
            v = &sv[i];
            break;
        }
        if (!old || (int32_t)(sv[i].started_ms - old->started_ms) < 0)
            old = &sv[i];
    }
    if (!v)
        v = old;
    lk = plat_lock();
    v->src.cluster = sp[pad].cluster;
    v->src.size = sp[pad].size;
    v->src.end = sp[pad].end;
    v->src.off = sp[pad].tag;
    v->src.buf = v->stage;
    v->src.len = v->src.pos = 0;
    v->src.tag_end = 0;
    v->src.hint.idx = v->src.hint.clus = 0;
    v->src.eof = v->src.err = 0;
    mp3dec_init(&v->dec);
    v->wr = v->rd = 0;
    v->frac = 0.0f;
    v->hz = 0;
    v->ch = 0;
    v->pad = (uint8_t)pad;
    v->eof = v->err = 0;
    v->started_ms = plat_ms();
    v->active = 1;
    plat_unlock(lk);
    sv_decode(v);                                  /* the first frame at once: the next block plays it */
    if ((int32_t)(v->wr - v->rd) <= (int32_t)(SV_RING - MP3_SAMPLES))
        sv_decode(v);                              /* and a second, so the voice's start rides out the first refill */
}

/* the voices into the program (the mix, and the headphones' bus beside the decks). hold: the sample waits, like the
 * decks' clock (the pause's own fade silences it either way) */
static void sample_render(float *mix, float *cue, uint32_t n, uint8_t hold)
{
    uint32_t vi, j;
    if (hold)
        return;
    for (vi = 0; vi < N_SV; vi++) {
        sampv_t *v = &sv[vi];
        float rate, pos;
        if (!v->active || !v->hz)
            continue;
        if (v->rd >= v->wr) {
            if (v->eof)
                v->active = 0;
            continue;
        }
        rate = (float)v->hz * (1.0f / (float)AX_HZ);
        pos = (float)v->rd + v->frac;
        for (j = 0; j < n; j++) {
            uint32_t i0 = (uint32_t)pos, i1 = i0 + 1u;
            float fr = pos - (float)i0, l, r;
            if (i1 >= v->wr) {                     /* the next frame is not published yet, or the file ended */
                pos = (float)i0;
                if (v->eof)
                    v->active = 0;
                break;
            }
            l = ((float)v->ring[i0 & (SV_RING - 1u)][0] * (1.0f / 32768.0f)) * (1.0f - fr) +
                ((float)v->ring[i1 & (SV_RING - 1u)][0] * (1.0f / 32768.0f)) * fr;
            r = ((float)v->ring[i0 & (SV_RING - 1u)][1] * (1.0f / 32768.0f)) * (1.0f - fr) +
                ((float)v->ring[i1 & (SV_RING - 1u)][1] * (1.0f / 32768.0f)) * fr;
            mix[2u * j] += l;
            mix[2u * j + 1u] += r;
            cue[2u * j] += l;
            cue[2u * j + 1u] += r;
            pos += rate;
        }
        v->rd = (uint32_t)pos;
        v->frac = pos - (float)v->rd;
        if (v->eof && v->rd >= v->wr)
            v->active = 0;
    }
}

/* the stick arrived, or went */
static void sample_scan_start(void)
{
    uint32_t i;
    for (i = 0; i < NPADS; i++)
        sp[i].loaded = 0;
    for (i = 0; i < N_SV; i++)
        sv[i].active = 0;
    ss_count = 0;
    ss_state = SS_OPEN;
}

static void sample_reset(void)
{
    uint32_t i;
    for (i = 0; i < NPADS; i++)
        sp[i].loaded = 0;
    for (i = 0; i < N_SV; i++)
        sv[i].active = 0;
    ss_count = 0;
    ss_state = SS_OFF;
}
