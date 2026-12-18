/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: a deck. Its file is read twice: the analysis stream, from the first frame to the last as fast as the
 * main loop allows (analysis.c), and the player, which decodes from the frame the automix chose into a ring of
 * 32 Ki frames (743 ms: more than the stick's slowest read). The render, in the audio interrupt, reads the ring:
 * either at the file's speed (a turntable's pitch: the tempo and the pitch move together, resampled when the file's
 * rate is not 44.1 kHz), or, when the setting keeps the key, by time stretching (WSOLA: every 256 output frames are
 * a segment of the file that the main loop placed where it joins best, and the render crossfades one segment into
 * the next).
 *
 * What the two share is either a single word (written once, read any time), or several words the main loop writes
 * between plat_lock and plat_unlock, or a block published once complete (RING_PUBLISH, as the platform's own rings
 * do). */

#define NEVER 0x7FFFFFFFu              /* a start time no block reaches: the deck waits */
#define DECK_BACK 440u                /* file frames behind its position the render may still read (a time-stretch
                                      * segment lies up to WS_S either side of where it should, and a hop back) */

typedef struct {
    float b0, b1, b2, a1, a2;         /* normalised (a0 = 1) */
} biquad_t;

typedef struct {
    uint8_t state;                    /* DK_* */
    uint8_t on;                       /* 1: the render plays it */
    uint8_t held;                     /* 1: silent by hand (its fader closed) */
    volatile uint8_t paused;          /* 1: held by hand (a black key): its clock and its sound with it */
    volatile uint8_t rew;             /* the pull-up: 1 it runs (the render reads the reversed stream), 2 it is
                                       * over and the deck goes back to its top */
    uint8_t synced;                   /* 1: it plays at the master tempo */
    uint8_t stretch;                  /* 1: time stretched; 0: the file's speed */
    uint8_t cue;                      /* 1: to the headphones (a SPLIT output) */
    uint8_t fade_pow;                 /* 1: equal power; 0: linear */
    uint8_t swap;                     /* 1: the bass and the rest fade apart */
    uint8_t eq_on, hp_on, flt;        /* the EQ: a shelf is not flat; the bass swap's filter; 0 off, 1 low pass, 2 high pass */
    uint8_t was_starve;
    uint8_t peof, perr, aerr;
    uint16_t track;                   /* its track in the playlist, 0xFFFF none */
    mp3src_t psrc, asrc;              /* the player's stream, the analysis's */
    mp3dec_t pdec, adec;
    mp3info_t info;
    analysis_t an;
    uint32_t aframe;                  /* the analysis stream's next MPEG frame */
    uint32_t pframe;                  /* the player's next MPEG frame (its file frame = pframe * 1152) */
    uint32_t base_ft;                 /* the file frame at the ring's index 0 */
    uint32_t end_ft;                  /* the file's length in frames once known, 0 before */
    uint32_t arm_t0;                  /* the start time the automix gave, published to the render once the ring is primed */
    float f_vol;                      /* the fader as the render applies it (it glides) */
    float s_lo[2][2], s_hi[2][2], s_hp[2][2];         /* the biquads' states, a channel each */
    float s_flt[2][2];                /* the filter's, a channel each */

    /* the main loop writes, the render reads */
    volatile float ft_start;          /* the file frame at the deck's time 0 */
    volatile float rate;              /* file frames an output frame */
    volatile float vol;               /* the fader, 0 .. 1 */
    volatile uint32_t t0;             /* the output frame at which the deck's own time is zero (NEVER: not yet) */
    volatile uint32_t rwr;            /* the reversed stream's frames handed over (the render reads below this) */
    volatile float r_pos;             /* the render's read position in the reversed stream */
    uint32_t rew_t0;                  /* the output frame the pull-up started at */
    uint32_t rew_p0;                  /* the file frame it started from (the stream counts back from it) */
    uint32_t rew_top;                 /* the next chunk's top, in file frames (the sweep walks down); 0: done */
    uint32_t rew_at;                  /* the file frame the producer's stream decodes next, 0xFFFFFFFF unpositioned */
    uint8_t cue_on;                   /* 1: a cue point is memorised (the cue key's first press) */
    uint32_t cue_ft;                  /* it, in file frames */
    volatile uint32_t fh_a, fh_b;     /* the fade of all but the bass: from ... to ... (the deck's own time) */
    volatile uint32_t fl_a, fl_b;     /* the fade of the bass (a bass swap) */
    volatile float fh_0, fh_1, fl_0, fl_1;
    volatile uint32_t ws_c[64];       /* time stretch: where each hop's segment starts, file frames */
    volatile uint32_t ws_pub;         /* how many hops are placed */
    volatile biquad_t eq_lo, eq_hi;
    volatile biquad_t flt_b;

    /* the render writes, the main loop reads */
    volatile uint32_t wr_ft;          /* the first file frame not in the ring */
    volatile uint32_t rd;             /* the oldest file frame the render still reads */
    volatile uint32_t starve;         /* the times the ring ran dry */
    volatile uint32_t ws_isr;         /* the hop being played */
    volatile uint8_t done;            /* 1: its fade is over at zero, or its file is at its end */
} deck_t;

static int16_t dk_ring[2][RING_FRAMES][2] PLAT_POOL;        /* 256 KiB */
static uint8_t dk_stage[4][MP3_STAGE] PLAT_POOL;           /* the streams' staging buffers */
static mp3d_sample_t ax_pcm[MP3_SAMPLES * 2u] PLAT_POOL;   /* a decoded frame: the decoders run one at a time */
static int16_t dk_revr[2][REW_RING] PLAT_POOL;             /* 16 KiB: the pull-ups' reversed streams */
static deck_t dk[2];

static void deck_reset(deck_t *d)
{
    uint32_t f = plat_lock();
    memset(d, 0, sizeof *d);
    d->state = DK_EMPTY;
    d->track = 0xFFFFu;
    d->t0 = NEVER;
    d->vol = d->f_vol = 1.0f;
    d->fh_0 = d->fh_1 = d->fl_0 = d->fl_1 = 1.0f;
    plat_unlock(f);
}

/* a deck that stops at once (the stick was pulled out) */
static void deck_halt(deck_t *d)
{
    uint32_t f = plat_lock();
    d->on = 0;
    d->t0 = NEVER;
    d->state = DK_EMPTY;
    d->cue_on = 0;                        /* its cue point went with its track */
    plat_unlock(f);
}

/* the shelves: RBJ's cookbook, at 250 Hz and 4 kHz */
static void deck_shelf(biquad_t *b, float gain_db, int high)
{
    float a = fm_expf(gain_db * 0.0575626f);               /* 10^(dB / 40) */
    float w0 = FM_TWO_PI * (high ? 4000.0f : 250.0f) / (float)AX_HZ;
    float cw = fm_cosf(w0), sw = fm_sinf(w0);
    float sq = fm_sqrtf(a);
    float alpha = 0.70710678f * sw;                        /* sin(w0)/2 * sqrt(2): S = 1 */
    float a0;
    if (high) {
        b->b0 = a * ((a + 1.0f) + (a - 1.0f) * cw + 2.0f * sq * alpha);
        b->b1 = -2.0f * a * ((a - 1.0f) + (a + 1.0f) * cw);
        b->b2 = a * ((a + 1.0f) + (a - 1.0f) * cw - 2.0f * sq * alpha);
        a0 = (a + 1.0f) - (a - 1.0f) * cw + 2.0f * sq * alpha;
        b->a1 = 2.0f * ((a - 1.0f) - (a + 1.0f) * cw);
        b->a2 = (a + 1.0f) - (a - 1.0f) * cw - 2.0f * sq * alpha;
    } else {
        b->b0 = a * ((a + 1.0f) - (a - 1.0f) * cw + 2.0f * sq * alpha);
        b->b1 = 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cw);
        b->b2 = a * ((a + 1.0f) - (a - 1.0f) * cw - 2.0f * sq * alpha);
        a0 = (a + 1.0f) + (a - 1.0f) * cw + 2.0f * sq * alpha;
        b->a1 = -2.0f * ((a - 1.0f) + (a + 1.0f) * cw);
        b->a2 = (a + 1.0f) + (a - 1.0f) * cw - 2.0f * sq * alpha;
    }
    b->b0 /= a0;
    b->b1 /= a0;
    b->b2 /= a0;
    b->a1 /= a0;
    b->a2 /= a0;
}

/* the bass swap's split: a second-order high pass at 150 Hz (the bass is what it leaves). Its design is
 * constant, so the coefficients are constants, in flash: w0 = 2*pi*150/44100 = 0.02137121,
 * alpha = sin(w0)/(2*0.70711) = 0.01511070, a0 = 1 + alpha = 1.01511070. (The old per-deck copy was
 * never written: deck_hp() existed but nothing called it, so every bass swap filtered with zeros.) */
static const biquad_t DHP = { 0.98500168f, -1.97000337f, 0.98500168f, -1.96977854f, 0.97022849f };

static void deck_set_eq(deck_t *d, float lo_db, float hi_db)
{
    uint32_t f = plat_lock();
    if (lo_db == 0.0f && hi_db == 0.0f) {
        d->eq_on = 0;
    } else {
        biquad_t b;
        d->eq_on = 1;
        deck_shelf(&b, lo_db, 0);
        d->eq_lo.b0 = b.b0, d->eq_lo.b1 = b.b1, d->eq_lo.b2 = b.b2, d->eq_lo.a1 = b.a1, d->eq_lo.a2 = b.a2;
        deck_shelf(&b, hi_db, 1);
        d->eq_hi.b0 = b.b0, d->eq_hi.b1 = b.b1, d->eq_hi.b2 = b.b2, d->eq_hi.a1 = b.a1, d->eq_hi.a2 = b.a2;
    }
    plat_unlock(f);
}

/* the DJ filter: a second-order Butterworth biquad (Q = 0.7071), low pass left of the knob's middle,
 * high pass right, off in the middle; the cutoff keeps the old mapping (200 Hz to ~17 kHz low pass,
 * 20 Hz to 8 kHz high pass). RBJ's cookbook, like the shelves: unlike the state-variable filter it
 * replaces, its poles stay well inside the unit circle for every cutoff the knob can ask (the old SVF
 * put its damping only at its high-pass output, never in its state loop: the poles sat ON the unit
 * circle and float rounding blew them up to inf, then NaN, within a second of engaging — the loud
 * noise, then the silence, the deck dead for good). The coefficients go out as one locked block; the
 * render's states are reset when the mode changes (off/low/high), a state left from another mode
 * would thump. */
static void deck_set_filter(deck_t *d, float knob)    /* -1 .. 1: low pass .. bypass .. high pass */
{
    uint32_t f = plat_lock();
    uint8_t mode = knob > -0.04f && knob < 0.04f ? 0u : (knob < 0.0f ? 1u : 2u);
    if (mode != d->flt) {
        memset(d->s_flt, 0, sizeof d->s_flt);
        d->flt = mode;
    }
    if (mode) {
        float fc = knob < 0.0f ? 200.0f * fm_powf(100.0f, 1.0f + knob) : 20.0f * fm_powf(400.0f, knob);
        float w0 = FM_TWO_PI * fc / (float)AX_HZ, cw = fm_cosf(w0), sw = fm_sinf(w0);
        float alpha = 0.70710678f * sw, a0 = 1.0f + alpha, t = mode == 1u ? (1.0f - cw) * 0.5f : (1.0f + cw) * 0.5f;
        d->flt_b.b0 = t / a0;
        d->flt_b.b1 = (mode == 1u ? 1.0f - cw : -(1.0f + cw)) / a0;
        d->flt_b.b2 = t / a0;
        d->flt_b.a1 = -2.0f * cw / a0;
        d->flt_b.a2 = (1.0f - alpha) / a0;
    }
    plat_unlock(f);
}

/* ---- the render's part (the audio interrupt) ---- */

#define DK_RG(i, c) ((float)ring[(i) & RING_MASK][c] * (1.0f / 32768.0f))

/* the fade's gain at the deck's own time t (g0 up to a, g1 from b) */
static inline float deck_fade(int32_t t, uint32_t a, uint32_t b, float g0, float g1, int law)
{
    if (t <= (int32_t)a)
        return g0;
    if (t >= (int32_t)b)
        return g1;
    {
        float u = (float)(uint32_t)(t - (int32_t)a) / (float)(b - a);
        if (law) {
            float x = g0 * g0 + (g1 * g1 - g0 * g0) * u;
            return x > 0.0f ? fm_sqrtf(x) : 0.0f;
        }
        return g0 + (g1 - g0) * u;
    }
}

static inline float deck_cubic(const int16_t (*ring)[2], int32_t i, float f, int c)
{
    float y0 = DK_RG(i - 1, c), y1 = DK_RG(i, c), y2 = DK_RG(i + 1, c), y3 = DK_RG(i + 2, c);
    return 0.5f * (2.0f * y1 + (y2 - y0) * f + (2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3) * f * f +
                   (3.0f * y1 - y0 - 3.0f * y2 + y3) * f * f * f);
}

static inline float deck_lin(const int16_t (*ring)[2], int32_t i, float f, int c)
{
    float y1 = DK_RG(i, c), y2 = DK_RG(i + 1, c);
    return y1 + (y2 - y1) * f;
}

static inline float deck_biquad(float b0, float b1, float b2, float a1, float a2, float x, float *s1, float *s2)
{
    float y = b0 * x + *s1;
    *s1 = b1 * x - a1 * y + *s2;
    *s2 = b2 * x - a2 * y;
    return y;
}

/* the deck's block: n frames from its own time t_first on (negative until it starts), added to mix, and to cue when
 * the deck is on the headphones */
static void deck_block(deck_t *d, const int16_t (*ring)[2], int32_t t_first, float *mix, float *cue, uint32_t n)
{
    uint32_t wr = d->wr_ft, end_ft = d->end_ft, j, pub = d->ws_pub;
    float rate = d->rate, fts = d->ft_start;
    float vol = d->vol, vs = d->f_vol;
    uint32_t fh_a = d->fh_a, fh_b = d->fh_b, fl_a = d->fl_a, fl_b = d->fl_b;
    float fh_0 = d->fh_0, fh_1 = d->fh_1, fl_0 = d->fl_0, fl_1 = d->fl_1;
    int stretch = d->stretch, swap = d->swap, law = d->fade_pow, eq_on = d->eq_on, hp_on = d->hp_on, flt = d->flt;
    float lo_b0 = d->eq_lo.b0, lo_b1 = d->eq_lo.b1, lo_b2 = d->eq_lo.b2, lo_a1 = d->eq_lo.a1, lo_a2 = d->eq_lo.a2;
    float hi_b0 = d->eq_hi.b0, hi_b1 = d->eq_hi.b1, hi_b2 = d->eq_hi.b2, hi_a1 = d->eq_hi.a1, hi_a2 = d->eq_hi.a2;
    float hp_b0 = DHP.b0, hp_b1 = DHP.b1, hp_b2 = DHP.b2, hp_a1 = DHP.a1, hp_a2 = DHP.a2;
    float fb0 = d->flt_b.b0, fb1 = d->flt_b.b1, fb2 = d->flt_b.b2, fa1 = d->flt_b.a1, fa2 = d->flt_b.a2;
    uint8_t was = d->was_starve;
    int32_t t_start = t_first;
    uint32_t last_k = d->ws_isr;

    for (j = 0; j < n; j++, t_first++) {
        float l, r, gh, gl, out0, out1;
        if (t_first < 0)
            continue;
        if (stretch) {
            uint32_t k = (uint32_t)t_first >> 8, jn = (uint32_t)t_first & (WS_H - 1u);
            uint32_t cc = k < pub ? d->ws_c[k & 63u] : (uint32_t)(fts + rate * (float)(k << 8));
            uint32_t cp = k ? (k - 1u < pub ? d->ws_c[(k - 1u) & 63u] : (uint32_t)(fts + rate * (float)((k - 1u) << 8))) : cc;
            /* hop 0 has no segment before it: A reads where B reads (a start or a retime would otherwise jump a hop
             * forward); from hop 1 on, A is the segment before, continued past its 256 frames */
            float pa = k ? (float)cp + rate * (float)(WS_H + jn) : (float)cc + rate * (float)jn,
                  pb = (float)cc + rate * (float)jn;
            float w = (float)jn * (1.0f / (float)WS_H);
            int32_t ia = (int32_t)pa, ib = (int32_t)pb;
            if ((uint32_t)ia + 1u >= wr || (uint32_t)ib + 1u >= wr || (end_ft && (uint32_t)ib + 2u >= end_ft)) {
                if (end_ft && (uint32_t)ib + 2u >= end_ft)
                    d->done = 1;
                if (!was) {
                    d->starve++;
                    was = 1;
                }
                continue;
            }
            l = deck_lin(ring, ia, pa - (float)ia, 0) * (1.0f - w) + deck_lin(ring, ib, pb - (float)ib, 0) * w;
            r = deck_lin(ring, ia, pa - (float)ia, 1) * (1.0f - w) + deck_lin(ring, ib, pb - (float)ib, 1) * w;
            last_k = k;
        } else {
            float p = fts + rate * (float)t_first;
            int32_t ip = (int32_t)p;
            if ((uint32_t)ip + 2u >= wr || (end_ft && (uint32_t)ip + 2u >= end_ft)) {
                if (end_ft && (uint32_t)ip + 2u >= end_ft)
                    d->done = 1;
                if (!was) {
                    d->starve++;
                    was = 1;
                }
                continue;
            }
            l = deck_cubic(ring, ip, p - (float)ip, 0);
            r = deck_cubic(ring, ip, p - (float)ip, 1);
        }
        was = 0;
        gh = deck_fade(t_first, fh_a, fh_b, fh_0, fh_1, law);
        gl = swap ? deck_fade(t_first, fl_a, fl_b, fl_0, fl_1, law) : gh;
        vs += 0.002f * (vol - vs);
        out0 = l;
        out1 = r;
        if (hp_on && swap) {                          /* the bass and the rest, each its own fade */
            float h = deck_biquad(hp_b0, hp_b1, hp_b2, hp_a1, hp_a2, out0, &d->s_hp[0][0], &d->s_hp[0][1]);
            out0 = h * gh + (out0 - h) * gl;
            h = deck_biquad(hp_b0, hp_b1, hp_b2, hp_a1, hp_a2, out1, &d->s_hp[1][0], &d->s_hp[1][1]);
            out1 = h * gh + (out1 - h) * gl;
        } else {
            out0 *= gh;
            out1 *= gh;
        }
        if (eq_on) {
            float y = deck_biquad(lo_b0, lo_b1, lo_b2, lo_a1, lo_a2, out0, &d->s_lo[0][0], &d->s_lo[0][1]);
            out0 = deck_biquad(hi_b0, hi_b1, hi_b2, hi_a1, hi_a2, y, &d->s_hi[0][0], &d->s_hi[0][1]);
            y = deck_biquad(lo_b0, lo_b1, lo_b2, lo_a1, lo_a2, out1, &d->s_lo[1][0], &d->s_lo[1][1]);
            out1 = deck_biquad(hi_b0, hi_b1, hi_b2, hi_a1, hi_a2, y, &d->s_hi[1][0], &d->s_hi[1][1]);
        }
        if (flt) {
            out0 = deck_biquad(fb0, fb1, fb2, fa1, fa2, out0, &d->s_flt[0][0], &d->s_flt[0][1]);
            out1 = deck_biquad(fb0, fb1, fb2, fa1, fa2, out1, &d->s_flt[1][0], &d->s_flt[1][1]);
        }
        out0 *= vs;
        out1 *= vs;
        mix[j * 2u] += out0;
        mix[j * 2u + 1u] += out1;
        if (cue) {
            cue[j * 2u] += out0;
            cue[j * 2u + 1u] += out1;
        }
    }
    d->f_vol = vs;
    d->was_starve = was;
    d->ws_isr = last_k;
    {
        float pos = fts + rate * (float)(t_start < 0 ? 0 : t_start);     /* where this block began in the file */
        float oldest = pos - (float)(stretch ? DECK_BACK : 2u);
        uint32_t rd = d->base_ft;
        if (oldest > (float)rd)
            rd = (uint32_t)oldest;
        d->rd = rd;
    }
    if (fh_b && t_first >= (int32_t)fh_b && fh_1 == 0.0f)
        d->done = 1;
}

/* the pull-up's sound: the reversed stream, read at the rising rate (a tape rewind, faster to the end), the
 * deck's fader on it, the headphones' copy too. The stream's frame j holds the file's sample that lies j frames
 * before where the pull-up started; the producer keeps rwr frames of it handed over. The deck's own timeline
 * fields stay where they were, so its position on the screen holds while the sound runs back. Over its run the
 * flag goes to 2: the main loop takes the deck back to its top */
static void deck_rew_block(deck_t *d, const int16_t *rev, float *mix, float *cue, uint32_t n, uint32_t of)
{
    uint32_t j, rwr = d->rwr, t0 = d->rew_t0;
    float rp = d->r_pos, vol = d->vol, vs = d->f_vol, last = 0.0f;
    uint8_t over = 0;
    for (j = 0; j < n; j++) {
        uint32_t t = of + j - t0;
        float u, r, p, y0, y1, y;
        int32_t ip;
        if (t >= REW_FRAMES) {
            over = 1;
            break;
        }
        u = (float)t * (1.0f / (float)REW_FRAMES);
        r = 1.0f + REW_SPIN * u * u;
        p = rp + r;
        if (p + 1.0f > (float)rwr) {
            y = last;                                /* the producer is behind: the sound holds where it is */
        } else {
            rp = p;
            ip = (int32_t)rp;
            y0 = (float)rev[ip & REW_MASK] * (1.0f / 32768.0f);
            y1 = (float)rev[(ip + 1) & REW_MASK] * (1.0f / 32768.0f);
            y = y0 + (y1 - y0) * (rp - (float)ip);
            last = y;
        }
        vs += 0.002f * (vol - vs);
        y *= vs;
        mix[j * 2u] += y;
        mix[j * 2u + 1u] += y;
        if (cue) {
            cue[j * 2u] += y;
            cue[j * 2u + 1u] += y;
        }
    }
    d->r_pos = rp;
    d->f_vol = vs;
    if (over)
        d->rew = 2u;
}

/* ---- the main loop's part ---- */

/* a track on the deck: its analysis stream opens the file and reads its first frame. 0, or -1 (the file is not
 * audio the decks play, or the stick could not be read): the deck is left empty */
static int deck_load(deck_t *d, int di, uint16_t track, uint32_t cluster, uint32_t size)
{
    mp3frm_t f;
    deck_reset(d);
    d->track = track;
    d->state = DK_LOADING;
    if (mp3_open(&d->asrc, cluster, size, dk_stage[di * 2u + 1u], &d->info) < 0)
        goto bad;
    if (mp3_first(&d->asrc, &d->adec, ax_pcm, &f, &d->info) <= 0)
        goto bad;
    an_reset(&d->an, f.hz, d->info.est_frames, d->info.bpm10);
    d->an.fpos[0] = f.off;
    an_feed(&d->an, ax_pcm, f.n, f.ch == 2u);
    d->aframe = 1;
    return 0;
bad:
    deck_reset(d);
    return -1;
}

/* one more MPEG frame of the analysis stream. 1 = a frame, 0 = nothing to do (the end, or a stream that stopped) */
static int deck_scan_step(deck_t *d)
{
    mp3frm_t f;
    int r;
    if (d->state == DK_EMPTY || d->an.state == AN_DONE || d->an.state == AN_FAIL || d->aerr)
        return 0;
    r = mp3_frame(&d->asrc, &d->adec, ax_pcm, &f);
    if (r < 0) {
        d->aerr = 1;
        an_end(&d->an, d->aframe * MP3_SAMPLES);           /* what was read is what there is */
        return 0;
    }
    if (r == 0) {
        an_end(&d->an, d->aframe * MP3_SAMPLES);
        if (!d->end_ft)
            d->end_ft = d->an.total_ft;
        return 0;
    }
    if (!(d->aframe & (FPOS_STEP - 1u)) && (d->aframe / FPOS_STEP) < FPOS_N)
        d->an.fpos[d->aframe / FPOS_STEP] = f.off;
    an_feed(&d->an, ax_pcm, f.n, f.ch == 2u);
    d->aframe++;
    return 1;
}

/* the player starts: at the output frame t0 (the automix's clock), from the file frame ft_start, at ratio (1: the
 * file's own tempo). stretched: the key stays, the tempo alone moves. The ring is filled from here; the start time
 * is handed to the render once it is primed (deck_prime). */
static void deck_arm(deck_t *d, int di, uint32_t t0, float ft_start, float ratio, int stretched)
{
    uint32_t fs, start, ent, f;
    fs = (uint32_t)ft_start / MP3_SAMPLES;
    start = fs >= 2u ? fs - 2u : 0u;                 /* two frames before: one the decoder borrows from, one to spare */
    ent = start / FPOS_STEP;
    if (ent >= FPOS_N)
        ent = 0;                                     /* past the table: from the top, skipping */
    d->psrc = d->asrc;                               /* the same file, read again: its own buffer, from the table's byte */
    d->psrc.buf = dk_stage[di * 2u];
    mp3_seek(&d->psrc, d->an.fpos[ent], &d->pdec);
    d->pframe = ent * FPOS_STEP;
    d->base_ft = fs ? (fs - 1u) * MP3_SAMPLES : 0u;
    d->peof = d->perr = 0;
    f = plat_lock();
    d->wr_ft = d->base_ft;
    d->rd = d->base_ft;
    d->ft_start = ft_start;
    d->rate = ratio * (float)d->an.fs / (float)AX_HZ;
    d->stretch = stretched ? 1 : 0;
    d->synced = ratio != 1.0f ? 1 : 0;
    d->ws_pub = 0;
    d->ws_isr = 0;
    d->arm_t0 = t0;
    d->t0 = NEVER;
    d->done = 0;
    d->starve = 0;
    d->was_starve = 0;
    d->end_ft = d->an.total_ft;
    d->on = 1;
    d->held = 0;
    d->paused = 0;                     /* the automix takes the deck back from a hand hold */
    d->rew = 0;                        /* ... and from a pull-up */
    d->state = DK_ARMED;
    plat_unlock(f);
}

/* an armed deck whose ring holds its first frames starts at the time it was given (or at once, when that passed) */
static void deck_prime(deck_t *d, uint32_t now)
{
    uint32_t f;
    if (d->state != DK_ARMED)
        return;
    if (d->paused)
        return;                                       /* held by hand: it waits at its start (a cue) */
    if (!d->perr && !d->peof && d->wr_ft < (uint32_t)d->ft_start + 2u * MP3_SAMPLES)
        return;
    f = plat_lock();
    d->t0 = d->arm_t0 > now + 512u ? d->arm_t0 : now + 512u;
    d->state = DK_PLAYING;
    plat_unlock(f);
}

/* one more MPEG frame of the player into the ring. 1 = a frame, 0 = nothing to do (caught up with the render, the
 * end, or an error) */
static int deck_play_step(deck_t *d, int di)
{
    mp3frm_t f;
    int r;
    uint32_t at, i;
    if (d->state == DK_EMPTY || d->peof || d->perr || d->rew)
        return 0;                                    /* a pull-up owns the player's stream while it runs */
    if ((int32_t)(d->wr_ft + MP3_SAMPLES) - (int32_t)(d->rd + RING_FRAMES - 16u) > 0)
        return 0;                                    /* the ring is full: a decode writes a whole MPEG frame (1152
                                                      * frames), so the room is checked for the frame whole — a
                                                      * one-frame check here let the last chunk overwrite up to
                                                      * 1151 frames the render was still reading */
    r = mp3_frame(&d->psrc, &d->pdec, ax_pcm, &f);
    if (r < 0)
        d->perr = 1;
    else if (r == 0)
        d->peof = 1;
    else {
        at = d->pframe * MP3_SAMPLES;
        if (at >= d->base_ft) {
            uint32_t idx = at & RING_MASK, lk = plat_lock();
            if (f.ch == 2u) {
                uint32_t n1 = RING_FRAMES - idx;
                if (n1 > MP3_SAMPLES)
                    n1 = MP3_SAMPLES;
                memcpy(&dk_ring[di][idx][0], ax_pcm, n1 * 2u * sizeof(int16_t));
                if (n1 < MP3_SAMPLES)
                    memcpy(&dk_ring[di][0][0], ax_pcm + n1 * 2u, (MP3_SAMPLES - n1) * 2u * sizeof(int16_t));
            } else {
                for (i = 0; i < MP3_SAMPLES; i++) {
                    dk_ring[di][(idx + i) & RING_MASK][0] = ax_pcm[i];
                    dk_ring[di][(idx + i) & RING_MASK][1] = ax_pcm[i];
                }
            }
            RING_PUBLISH();
            d->wr_ft = at + MP3_SAMPLES;
            plat_unlock(lk);
        }
        d->pframe++;
        return 1;
    }
    if (!d->end_ft)
        d->end_ft = d->wr_ft;
    return 0;
}

/* one step of a pull-up's producer. The sweep is re-read from the file, a chunk at a time, backwards: the
 * chunk's frames are decoded forward from the analysis's nearest noted position (the frames before the chunk
 * are the decoder's warm-up) and land straight in the reversed stream at their own places — the stream's frame
 * j holds the file's sample j frames before where the pull-up started, so the render, reading the stream
 * forward at its rising rate, hears the file run back. The stream's frontier moves when the chunk is whole
 * (its frames were written last to first), and a chunk is only begun when the render has read to within a
 * chunk of that frontier: its writes would otherwise run over sound the render is still reading. 1 = it did
 * work. Main loop, in the decoders' budget: the deck's own player stream sleeps while the pull-up owns it.
 * The pull-up gives up (the flag to 2, the deck still goes back to its top) when the sweep walks past the
 * noted positions, when the analysis has not walked where the sweep needs, or on a read error */
static int deck_rew_step(deck_t *d, int di)
{
    mp3frm_t f;
    uint32_t hi, lo, e, at, j, k, lk;
    int r;
    if (d->rew != 1u)
        return 0;
    hi = d->rew_top;
    if (!hi) {                                       /* the sweep walked down to the file's first frame */
        d->rew = 2u;
        return 0;
    }
    lo = hi > (uint32_t)(REW_CHUNK * MP3_SAMPLES) ? hi - (uint32_t)(REW_CHUNK * MP3_SAMPLES) : 0u;
    if ((int32_t)(d->rwr - (uint32_t)d->r_pos) > (int32_t)(REW_RING - REW_CHUNK * MP3_SAMPLES - 1u))
        return 0;                                    /* the render is too far behind the frontier: wait for it */
    if (d->rew_at == 0xFFFFFFFFu) {                  /* the stream is not on this chunk: to the analysis's
                                                      * nearest noted position at or below it */
        e = lo / ((uint32_t)FPOS_STEP * MP3_SAMPLES);
        if (e >= FPOS_N) {
            d->rew = 2u;
            return 0;
        }
        if (e > d->aframe / FPOS_STEP)
            e = d->aframe / FPOS_STEP;               /* the analysis has not walked this far yet: from the last
                                                      * place it did (the warm-up runs longer) */
        mp3_seek(&d->psrc, d->an.fpos[e], &d->pdec);
        d->pframe = e * FPOS_STEP;
        d->rew_at = e * FPOS_STEP * MP3_SAMPLES;
        return 1;
    }
    r = mp3_frame(&d->psrc, &d->pdec, ax_pcm, &f);
    if (r <= 0) {                                    /* a read error, or the file's end in the sweep's way */
        if (r < 0)
            d->perr = 1;
        d->rew = 2u;
        return 1;
    }
    at = d->pframe * MP3_SAMPLES;
    d->pframe++;
    d->rew_at = at + MP3_SAMPLES;
    if (at >= hi) {                                  /* the stream passed the chunk: on to the next one */
        lk = plat_lock();
        d->rwr = d->rew_p0 - lo;                     /* the chunk is whole in the stream: the render may read it */
        plat_unlock(lk);
        d->rew_top = lo;
        d->rew_at = 0xFFFFFFFFu;
        if (!lo)
            d->rew = 2u;                             /* that was the file's first chunk: the sweep is complete */
        return 1;
    }
    if (at >= lo) {                                  /* a frame of the chunk: into the stream, reversed */
        lk = plat_lock();
        for (k = 0; k < f.n; k++) {
            j = d->rew_p0 - 1u - at - k;
            dk_revr[di][j & REW_MASK] = f.ch == 2u ? (int16_t)((ax_pcm[2u * k] + ax_pcm[2u * k + 1u]) / 2)
                                                    : ax_pcm[k];
        }
        plat_unlock(lk);
    }
    return 1;
}

/* time stretch: the next hops' segments, where each joins the one before best. The render crossfades the segment
 * before continued past its 256 frames (its 256..512) against the candidate from its frame 0; the search matches the
 * first half of that window (256..384) against the candidate's first half, so the middle of the crossfade (where the
 * two weigh the same) lines up */
static void deck_wsola(deck_t *d, int di)
{
    const int16_t (*ring)[2] = dk_ring[di];
    float q = d->rate;
    if (!d->stretch)
        return;
    while (d->ws_pub <= d->ws_isr + 48u) {
        uint32_t k = d->ws_pub, cprev;
        int32_t nom, s, best, j;
        float bv, nomf = d->ft_start + q * (float)(k << 8);
        nom = (int32_t)nomf;
        if (k == 0) {
            d->ws_c[0] = (uint32_t)nom;
            RING_PUBLISH();
            d->ws_pub = 1;
            continue;
        }
        if ((int32_t)d->wr_ft < nom + (int32_t)(2u * WS_H + WS_S + 4u))
            break;                                   /* the file is not read this far yet */
        if (nom - (int32_t)(WS_H + WS_S + 8u) < (int32_t)d->rd)
            break;                                   /* what the segment before ends with is gone */
        cprev = d->ws_c[(k - 1u) & 63u];
        best = nom;
        bv = -1e30f;
        for (s = nom - (int32_t)WS_S; s <= nom + (int32_t)WS_S; s += 4) {
            float sc = 0.0f;
            for (j = 0; j < (int32_t)(WS_H / 2u); j += 4) {
                float pa = (float)cprev + q * (float)(WS_H + (uint32_t)j), pb = (float)s + q * (float)j;
                int32_t ia = (int32_t)pa, ib = (int32_t)pb;
                float fa = pa - (float)ia, fb = pb - (float)ib;
                float a0 = DK_RG(ia, 0) + (DK_RG(ia + 1, 0) - DK_RG(ia, 0)) * fa;
                float a1 = DK_RG(ia, 1) + (DK_RG(ia + 1, 1) - DK_RG(ia, 1)) * fa;
                float b0 = DK_RG(ib, 0) + (DK_RG(ib + 1, 0) - DK_RG(ib, 0)) * fb;
                float b1 = DK_RG(ib, 1) + (DK_RG(ib + 1, 1) - DK_RG(ib, 1)) * fb;
                sc += (a0 + a1) * (b0 + b1);
            }
            if (sc > bv) {
                bv = sc;
                best = s;
            }
        }
        for (s = best - 3; s <= best + 3; s++) {      /* and around the best, every frame */
            float sc = 0.0f;
            for (j = 0; j < (int32_t)(WS_H / 2u); j += 2) {
                float pa = (float)cprev + q * (float)(WS_H + (uint32_t)j), pb = (float)s + q * (float)j;
                int32_t ia = (int32_t)pa, ib = (int32_t)pb;
                float fa = pa - (float)ia, fb = pb - (float)ib;
                float a0 = DK_RG(ia, 0) + (DK_RG(ia + 1, 0) - DK_RG(ia, 0)) * fa;
                float a1 = DK_RG(ia, 1) + (DK_RG(ia + 1, 1) - DK_RG(ia, 1)) * fa;
                float b0 = DK_RG(ib, 0) + (DK_RG(ib + 1, 0) - DK_RG(ib, 0)) * fb;
                float b1 = DK_RG(ib, 1) + (DK_RG(ib + 1, 1) - DK_RG(ib, 1)) * fb;
                sc += (a0 + a1) * (b0 + b1);
            }
            if (sc > bv) {
                bv = sc;
                best = s;
            }
        }
        d->ws_c[k & 63u] = (uint32_t)best;
        RING_PUBLISH();
        d->ws_pub = k + 1u;
    }
}

/* where the deck is in its file, in file frames (the render's position, a moment ago) */
static uint32_t deck_pos(const deck_t *d)
{
    if (d->state != DK_PLAYING)
        return 0;
    return d->rd + (d->stretch ? DECK_BACK : 2u);
}
