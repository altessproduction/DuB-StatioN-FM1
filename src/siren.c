/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the dub siren's voice, DUB-BOX-FM1's (see siren.h). Main loop except siren_render. */

static const char *const SIR_NAME[NSIR] = { "PRESET", "WAVE", "PITCH", "ECHO", "REVERB",
                                            "SWEEP", "SPEED", "LFO", "SYNC", "LEVEL" };
static const char *const SIR_WAVE_NAMES[SIW_N] = { "SINE", "TRIANGLE", "SAW", "SQUARE", "PULSE" };
static const char *const SIR_LFO_NAMES[] = { "WAIL", "HILO", "RAMP", "SWEEP", "SPACE" };
static const char *const SIR_SYNC_NAMES[] = { "FREE", "1/4 BEAT", "1/2 BEAT", "1 BEAT" };
static const char *const SIR_PAGE_NAMES[] = { "PRESETS", "MODULATION" };
static const float SIR_BEAT[] = { 0.25f, 0.5f, 1.0f };              /* what a synced LFO's period is */

/* the twelve présets, DUBSTATION's (its base pitch, its slow LFO's rate and its depth): the pitch in
 * semitones from A3, the sweep in semitones, the wave and the LFO's curve chosen for the character —
 * the old sine and triangle curves are WAILs now, the old squares are HILOs. The voice's shape only —
 * the sends, the level and the echo's knobs are not a préset's business, a hand leaves them where
 * they were */
typedef struct {
    const char *name;
    int8_t ton, swp;
    uint8_t wav, lfw;
    float lhz;
} sir_pre_t;
static const sir_pre_t SIR_PRESETS[SIR_NPRE] = {
    { "WAIL",   14, 10, SIW_SIN, 0u,  0.18f },
    { "CHOP",   23,  0, SIW_SQR, 1u,  1.12f },
    { "SOFT",   21,  4, SIW_SIN, 0u,  1.31f },
    { "YELP",   11,  2, SIW_SQR, 0u,  6.40f },
    { "MOAN",   19,  9, SIW_SIN, 0u,  0.48f },
    { "STEP",   16, 12, SIW_SQR, 1u,  0.37f },
    { "ALARM",  33,  7, SIW_SIN, 0u,  2.30f },
    { "DEEP",    0, 20, SIW_SAW, 0u,  0.56f },
    { "CRUSH",  15,  9, SIW_SAW, 0u,  3.70f },
    { "TONE",    4,  2, SIW_SIN, 0u,  0.10f },
    { "RING",   16, 13, SIW_SIN, 0u, 25.00f },
    { "FAT",     5,  6, SIW_SAW, 0u,  0.35f },
};

typedef struct {
    uint8_t on, wav, lfw, syn;         /* the gate (the fire key's level, read in the render); the waves; the sync */
    uint8_t page, pre;                 /* the module's page, 0..1; the préset last loaded */
    int32_t ton;                       /* the sweep's centre, semitones from A3 (220 Hz) */
    int32_t swp;                       /* how far the LFO sweeps it, semitones */
    int32_t esnd, rsnd;                /* the sends: what the voice feeds the echo, 0..100 %; what it
                                        * hands the reverb, 0..100 % */
    int32_t gain;                      /* the siren's level, dB (-24..+6) */
    float lhz;                         /* the LFO's rate, when it is free */
    /* DUB-BOX's engine: the oscillator and the LFO run 32-bit phases, the gate's level slews a unit
     * a sample, the LFO's value lives in Q15 whatever the bus's scale */
    uint32_t ph, lph, ph_inc, lph_inc;
    int32_t lfo_val, lfo_tgt;
    uint32_t rnd;
    int lev, lev_cur;
} siren_t;

static siren_t sir PLAT_POOL;       /* zeroed at boot as .bss is (the .bss has no room): the defaults go in
                                     * siren_init, called once at boot */

static void preset_load(int p)
{
    const sir_pre_t *d = &SIR_PRESETS[p];
    sir.pre = (uint8_t)p;
    sir.ton = d->ton;
    sir.swp = d->swp;
    sir.wav = d->wav;
    sir.lfw = d->lfw;
    sir.lhz = d->lhz;
    sir.syn = 0;                    /* the rate is in hertz: a loaded préset sweeps free */
}

static void siren_init(void)
{
    sir.esnd = 100;                 /* what the voice feeds the echo: the whole of it */
    sir.rsnd = 45;                /* the voice feeds the reverb at 45: was 35, the user's unit heard the
                                    * siren's reverb barely — the echo takes the whole voice (100), the
                                    * reverb was the quiet one of the two sends (1.3.0) */
    sir.gain = -6;
    sir.rnd = 0x1234567u;
    preset_load(0);                 /* and WAIL, DUBSTATION's first, for the voice's shape */
}

static int siren_on(void) { return (int)sir.on; }

static const char *siren_row(int r) { return SIR_NAME[r < NSIR ? r : 0]; }

static int siren_page(void) { return (int)sir.page; }

static void siren_page_open(void) { sir.page = 0; }    /* in from outside: the first page */

static int siren_page_next(void)
{
    if (++sir.page > 1u) {              /* past the second: out, and the walk starts over next time */
        sir.page = 0;
        return 0;
    }
    return (int)sir.page;
}

static const char *siren_page_name(int p) { return SIR_PAGE_NAMES[p < 2 ? (uint32_t)p : 0u]; }

static int siren_gain_db(void) { return (int)sir.gain; }

static int siren_revsend(void) { return (int)sir.rsnd; }

static int siren_pre(void) { return (int)sir.pre; }

static int siren_wav(void) { return (int)sir.wav; }

static int siren_ton(void) { return (int)sir.ton; }

static int siren_esnd(void) { return (int)sir.esnd; }

static int siren_swp(void) { return (int)sir.swp; }

static int siren_spd_x10(void) { return (int)(sir.lhz * 10.0f + 0.5f); }

static int siren_lfw(void) { return (int)sir.lfw; }

static int siren_syn(void) { return (int)sir.syn; }

/* a hertz into a 32-bit phase step: hz * 2^32 / 44100 */
static uint32_t sir_hz_inc(float hz)
{
    return (uint32_t)(hz * 4294967296.0f / (float)AX_HZ);
}

/* the LFO's curve at t = 0..255, Q15 out. The symmetry sits at DUB-BOX's neutral (a = 127: each
 * curve's say splits the period in two equal parts) */
static int32_t sir_shape(uint8_t type, uint32_t t)
{
    uint32_t a = 127u;
    switch (type) {
    case 1u:                                            /* HILO: the two tone */
        return t < a ? 32767 : -32767;
    case 2u:                                            /* RAMP: the yelp's charge and snap */
        return t < a ? (int32_t)(-32767 + (int32_t)(t * 65534u / a)) : -32767;
    case 3u:                                            /* SWEEP: the fall */
        return t < a ? (int32_t)(32767 - (int32_t)(t * 65534u / a)) : -32767;
    default:                                            /* WAIL: the slow up and down (SPACE never
                                                         * shapes: the wander rules, in the tick) */
        return t < a ? (int32_t)(-32767 + (int32_t)(t * 65534u / a))
                     : (int32_t)(32767 - (int32_t)((t - a) * 65534u / (256u - a)));
    }
}

/* one wave value at a 32-bit phase, in -1..1 */
static float sir_osc(uint8_t w, uint32_t ph)
{
    switch (w) {
    case SIW_TRI: {
        uint32_t x = ph >> 16;
        int32_t y = (ph >> 30) & 1u ? (int32_t)(65535u - x) : (int32_t)x;
        return (float)y * (1.0f / 32768.0f) - 1.0f;
    }
    case SIW_SAW:
        return (float)(int32_t)(ph >> 16) * (1.0f / 32768.0f) - 1.0f;
    case SIW_SQR:
        return ph >> 31 ? -1.0f : 1.0f;
    case SIW_PLS:
        return (ph >> 30) == 0u ? 1.0f : -1.0f;
    default:
        return fm_sinf((float)ph * (6.2831853f / 4294967296.0f));
    }
}

/* one sample of the voice: the LFO's value, the pitch swept by it, the gate's level slewing a unit a
 * sample (DUB-BOX's own ~3 ms, no click either way) */
static float sir_tick(float sg)
{
    int32_t lfo, lev;
    uint32_t inc;
    if (sir.lfw == 4u) {                /* SPACE: the sample and hold — a new target every LFO turn,
                                         * smoothed the harder the deeper */
        if (sir.lph < sir.lph_inc)
            sir.lfo_tgt = (int32_t)(sir.rnd = sir.rnd * 1664525u + 1013904223u) >> 16;
        sir.lfo_val += (sir.lfo_tgt - sir.lfo_val) >> 8;
    } else
        sir.lfo_val = sir_shape(sir.lfw, sir.lph >> 24);
    lfo = sir.lfo_val;
    inc = (uint32_t)((float)sir.ph_inc *
                     fm_exp2f((float)lfo * ((float)sir.swp / (12.0f * 32767.0f))));
    sir.ph += inc;
    sir.lph += sir.lph_inc;
    lev = sir.lev_cur;
    lev += sir.lev > lev ? 1 : sir.lev < lev ? -1 : 0;
    sir.lev_cur = lev;
    if (!sir.lev && !lev)
        return 0.0f;
    return sir_osc(sir.wav, sir.ph) * ((float)lev * (1.0f / 127.0f)) * 0.7f * sg;
}

/* the préset, P's and page 1's K1: one step further or back, and its voice is in */
static void sir_preset(int32_t e)
{
    preset_load((sir.pre + (e > 0 ? 1u : SIR_NPRE - 1u)) % SIR_NPRE);
}

/* the LFO's rate, A's and page 2's K2: a hand on it takes the sync off */
static int sir_speed(int32_t e)
{
    if (sir.syn) {
        sir.syn = 0;
        return SIR_SYN;
    }
    sir.lhz = fm_clampf(sir.lhz * fm_exp2f((float)e * 0.2f), 0.1f, 25.0f);
    return SIR_SPD;
}

/* a knob turned on the module: the row it changed, or -1. The page gives the four knobs their duties;
 * P and A keep theirs on both pages */
static int siren_turn(int k, int32_t e, int shift)
{
    switch (k) {
    case EN_PRESET:                         /* P: the préset, on either page (it is the knob's name) */
        sir_preset(e);
        return SIR_PRE;
    case EN_ALGO:                           /* A: the LFO's rate, on either page */
        return sir_speed(e);
    case EN_K1:
        if (sir.page == 0u) {
            sir_preset(e);
            return SIR_PRE;
        }
        sir.swp = clamp(sir.swp + (int)e, 0, 24);
        return SIR_SWP;
    case EN_K2:
        if (sir.page == 0u) {
            sir.wav = (uint8_t)((sir.wav + (e > 0 ? 1u : SIW_N - 1u)) % SIW_N);
            return SIR_WAV;
        }
        return sir_speed(e);
    case EN_K3:
        if (sir.page == 0u) {
            sir.ton = clamp(sir.ton + (int)e, 0, 36);
            return SIR_TON;
        }
        sir.lfw = (uint8_t)((sir.lfw + (e > 0 ? 1u : 5u - 1u)) % 5u);
        return SIR_LFW;
    case EN_K4:
        if (sir.page == 0u) {
            if (shift) {
                sir.rsnd = clamp(sir.rsnd + (int)e, 0, 100);
                return SIR_REV;
            }
            sir.esnd = clamp(sir.esnd + (int)e, 0, 100);
            return SIR_ESN;
        }
        if (shift) {
            sir.gain = clamp(sir.gain + (int)e, -24, 6);
            return SIR_GN;
        }
        sir.syn = (uint8_t)((sir.syn + (e > 0 ? 1u : 4u - 1u)) % 4u);
        return SIR_SYN;
    default:
        return -1;
    }
}

static void siren_value(int r, char *v, uint32_t max)
{
    switch (r) {
    case SIR_PRE:
        ax_cpy(v, SIR_PRESETS[sir.pre].name, max);
        return;
    case SIR_TON:
        ax_int(v, (int32_t)sir.ton);
        ax_cat(v, " SEMITONES", max);
        return;
    case SIR_ESN:
        ax_int(v, (int32_t)sir.esnd);
        ax_cat(v, " %", max);
        return;
    case SIR_REV:
        ax_int(v, (int32_t)sir.rsnd);
        ax_cat(v, " %", max);
        return;
    case SIR_SWP:
        ax_int(v, (int32_t)sir.swp);
        ax_cat(v, " SEMITONES", max);
        return;
    case SIR_SPD:
        ax_tenths(v, (int32_t)(sir.lhz * 10.0f + 0.5f));
        ax_cat(v, " HZ", max);
        return;
    case SIR_WAV:
        ax_cpy(v, SIR_WAVE_NAMES[sir.wav], max);
        return;
    case SIR_LFW:
        ax_cpy(v, SIR_LFO_NAMES[sir.lfw], max);
        return;
    case SIR_SYN: {
        if (sir.syn && am_master_set) {
            ax_cpy(v, SIR_SYNC_NAMES[sir.syn], max);
            ax_cat(v, " (", max);
            ax_tenths(v + ax_len(v), (int32_t)(am_master * 10.0f + 0.5f));
            ax_cat(v, " BPM)", max);
        } else {
            ax_cpy(v, SIR_SYNC_NAMES[sir.syn], max);
        }
        return;
    }
    default:
        ax_int(v, (int32_t)sir.gain);
        ax_cat(v, " DB", max);
        return;
    }
}

/* the voice into the program: DUB-BOX's siren, its gate the fire key's LEVEL from sir_ax_keys (the
 * main loop's last scan publishes it there) — a tap held past any scan sounds, no stall can eat it.
 * The voice is dry, straight in, plus its two sends: the tape echo's (echo_in, what the FX button's
 * module repeats) and the reverb's (sir_send). hold: it waits out a pause with the rest */
static void siren_render(float *mix, float *cue, uint32_t n, uint8_t hold)
{
    uint32_t i;
    float lrate, es, sg, fc;
    memset(sir_send, 0, sizeof sir_send);       /* the reverb's send: the caller takes what this block carries */
    memset(echo_in, 0, sizeof echo_in);         /* the echo's send, the same */
    sir.on = (uint8_t)(sir_ax_keys >> SIR_KEY & 1u);    /* the gate: the key's level, the last scan's */
    echo_live = (uint8_t)(sir.on && sir.esnd > 0 && !hold);   /* the tape reads its send this block */
    sir.lev = sir.on ? 127 : 0;
    if (!sir.on || hold)
        return;
    sg = fm_db2lin((float)sir.gain);
    es = sir.esnd * 0.01f;                      /* what the voice feeds the echo's input */
    lrate = (sir.syn && am_master_set ? am_master / 60.0f * SIR_BEAT[sir.syn - 1u] : sir.lhz);
    sir.lph_inc = sir_hz_inc(lrate);
    fc = 220.0f * fm_exp2f((float)sir.ton * (1.0f / 12.0f));
    if (fc < 150.0f)
        fc = 150.0f;
    else if (fc > 2000.0f)
        fc = 2000.0f;
    sir.ph_inc = sir_hz_inc(fc);
    for (i = 0; i < n; i++) {
        float v = sir_tick(sg);
        mix[2u * i] += v;                       /* the voice, dry, into the program and the headphones */
        mix[2u * i + 1u] += v;
        cue[2u * i] += v;
        cue[2u * i + 1u] += v;
        sir_send[i] = v * ((float)sir.rsnd * 0.01f);   /* the reverb's send: the voice, dry */
        echo_in[i] = v * es;                           /* the echo's send */
    }
}
