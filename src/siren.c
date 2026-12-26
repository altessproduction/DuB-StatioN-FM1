/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the dub siren's voice, DUB-BOX-FM1's (see siren.h). Main loop except siren_render. */

static const char *const SIR_NAME[NSIR] = { "PRESET", "WAVE", "PITCH", "ECHO", "REVERB",
                                            "SWEEP", "SPEED", "LFO", "SYNC", "LEVEL", "GLIDE" };
static const char *const SIR_WAVE_NAMES[SIW_N] = { "SINE", "TRIANGLE", "SAW", "SQUARE", "PULSE" };
static const char *const SIR_LFO_NAMES[] = { "WAIL", "HILO", "RAMP", "SWEEP", "SPACE" };
static const char *const SIR_SYNC_NAMES[] = { "FREE", "1/4 BEAT", "1/2 BEAT", "1 BEAT" };
static const char *const SIR_PAGE_NAMES[] = { "PRESETS", "MODULATION" };
static const float SIR_BEAT[] = { 0.25f, 0.5f, 1.0f };              /* what a synced LFO's period is */

/* the twelve présets, DUBSTATION's (its base pitch, its slow LFO's rate and its depth) in a compact
 * shape — one byte a parameter, the rate in tenths of a hertz — portable in flash
 * as it lies, and the same bytes a SysEx dump would carry. The pitch in semitones from A3, the sweep
 * in semitones, the wave and the LFO's curve chosen for the character — the old sine and triangle
 * curves are WAILs now, the old squares are HILOs. The voice's shape only — the sends, the level, the
 * glide and the echo's knobs are not a préset's business, a hand leaves them where they were */
typedef struct {
    const char *name;
    uint8_t ton, swp, wav, lfw, lhz10;   /* the rate in tenths of a hertz: RING's 25.0 Hz is 250, one
                                          * byte holds it */
} sir_pre_t;
static const sir_pre_t SIR_PRESETS[SIR_NPRE] = {
    { "WAIL",   14, 10, SIW_SIN, 0u,   2u },
    { "CHOP",   23,  0, SIW_SQR, 1u,  11u },
    { "SOFT",   21,  4, SIW_SIN, 0u,  13u },
    { "YELP",   11,  2, SIW_SQR, 0u,  64u },
    { "MOAN",   19,  9, SIW_SIN, 0u,   5u },
    { "STEP",   16, 12, SIW_SQR, 1u,   4u },
    { "ALARM",  33,  7, SIW_SIN, 0u,  23u },
    { "DEEP",    0, 20, SIW_SAW, 0u,   6u },
    { "CRUSH",  15,  9, SIW_SAW, 0u,  37u },
    { "TONE",    4,  2, SIW_SIN, 0u,   1u },
    { "RING",   16, 13, SIW_SIN, 0u, 250u },
    { "FAT",     5,  6, SIW_SAW, 0u,   4u },
};

/* the rows' descriptor: the bounds, the default and the name in
 * one table — siren_init seeds from it, siren_turn clamps by it, the screen's names are SIR_NAME's.
 * UI, bornes et défaut au même endroit. The rate row speaks tenths of a hertz; the préset's shape is
 * the voice's own seed, so those rows' defaults only echo what preset 0 carries */
typedef struct { int32_t mn, mx, df; } sir_desc_t;
static const sir_desc_t SIR_DESC[NSIR] = {
    [SIR_PRE] = { 0, SIR_NPRE - 1, 0 },
    [SIR_WAV] = { 0, SIW_N - 1,     0 },
    [SIR_TON] = { 0, 36,           14 },
    [SIR_ESN] = { 0, 100,         100 },
    [SIR_REV] = { 0, 100,          45 },
    [SIR_SWP] = { 0, 24,           10 },
    [SIR_SPD] = { 1, 250,           2 },    /* tenths of a hertz: 0.1 .. 25.0 */
    [SIR_LFW] = { 0, 4,             0 },
    [SIR_SYN] = { 0, 3,             0 },
    [SIR_GN]  = { -24, 6,          -6 },
    [SIR_GLD] = { 0, 10,            0 },
};

typedef struct {
    uint8_t on, wav, lfw, syn;         /* the gate (the fire key's level, read in the render); the waves; the sync */
    uint8_t page, pre;                 /* the module's page, 0..1; the préset last loaded */
    uint8_t gld, open_prev;            /* the glide, 0 OFF..10; whether the gate sang the last block (a
                                        * fresh note snaps to its pitch, it does not glide from silence) */
    int8_t pad;                        /* the pad grid's pitch now held, semitones (-1 none) — the render
                                        * sets it, the tests read it */
    int32_t ton;                       /* the sweep's centre, semitones from A3 (220 Hz) */
    int32_t swp;                       /* how far the LFO sweeps it, semitones */
    int32_t esnd, rsnd;                /* the sends: what the voice feeds the echo, 0..100 %; what it
                                        * hands the reverb, 0..100 % */
    int32_t gain;                      /* the siren's level, dB (-24..+6) */
    float lhz;                         /* the LFO's rate, when it is free */
    /* DUB-BOX's engine: the oscillator and the LFO run 32-bit phases, the gate's level slews a unit
     * a sample, the LFO's value lives in Q15 whatever the bus's scale. inc_cur is the base increment
     * as it sounds, gliding to ph_inc when the GLIDE is on — the slide between two pads */
    uint32_t ph, lph, ph_inc, lph_inc, inc_cur;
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
    sir.lhz = (float)d->lhz10 * 0.1f;
    sir.syn = 0;                    /* the rate is in hertz: a loaded préset sweeps free */
}

static void siren_init(void)
{
    sir.esnd = SIR_DESC[SIR_ESN].df;    /* the defaults live in the descriptor */
    sir.rsnd = SIR_DESC[SIR_REV].df;    /* the voice feeds the reverb at 45: was 35, the user's unit heard the
                                         * siren's reverb barely — the echo takes the whole voice (100), the
                                         * reverb was the quiet one of the two sends (1.3.0) */
    sir.gain = SIR_DESC[SIR_GN].df;
    sir.gld = (uint8_t)SIR_DESC[SIR_GLD].df;
    sir.pad = -1;
    sir.rnd = 0x1234567u;
    preset_load(SIR_DESC[SIR_PRE].df);  /* and WAIL, DUBSTATION's first, for the voice's shape */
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

static int siren_gld(void) { return (int)sir.gld; }

static int siren_pad(void) { return (int)sir.pad; }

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
 * sample (DUB-BOX's own ~3 ms, no click either way). The base increment glides to its target — the
 * GLIDE, a one-pole on the delta, its time constant 400/gld ms (a fresh note snaps:
 * siren_render sets inc_cur to the target when the gate opens) */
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
    if (sir.gld) {
        int32_t d = (int32_t)sir.ph_inc - (int32_t)sir.inc_cur;
        if (d > 1 || d < -1) {
            d = (int32_t)((float)d * ((float)sir.gld * (1.0f / 17640.0f)));
            if (!d)
                d = sir.ph_inc > sir.inc_cur ? 1 : -1;
            sir.inc_cur = (uint32_t)((int32_t)sir.inc_cur + d);
        } else
            sir.inc_cur = sir.ph_inc;
    } else
        sir.inc_cur = sir.ph_inc;
    inc = (uint32_t)((float)sir.inc_cur *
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

/* the LFO's rate, A's and page 2's K2: a hand on it takes the sync off. The bounds are the
 * descriptor's, in tenths of a hertz */
static int sir_speed(int32_t e)
{
    if (sir.syn) {
        sir.syn = 0;
        return SIR_SYN;
    }
    sir.lhz = fm_clampf(sir.lhz * fm_exp2f((float)e * 0.2f),
                        (float)SIR_DESC[SIR_SPD].mn * 0.1f, (float)SIR_DESC[SIR_SPD].mx * 0.1f);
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
        sir.swp = clamp(sir.swp + (int)e, SIR_DESC[SIR_SWP].mn, SIR_DESC[SIR_SWP].mx);
        return SIR_SWP;
    case EN_K2:
        if (sir.page == 0u) {
            sir.wav = (uint8_t)((sir.wav + (e > 0 ? 1u : SIW_N - 1u)) % SIW_N);
            return SIR_WAV;
        }
        return sir_speed(e);
    case EN_K3:
        if (sir.page == 0u) {
            sir.ton = clamp(sir.ton + (int)e, SIR_DESC[SIR_TON].mn, SIR_DESC[SIR_TON].mx);
            return SIR_TON;
        }
        if (shift) {                               /* the glide, the slide between pads */
            sir.gld = (uint8_t)clamp((int)sir.gld + (int)e, SIR_DESC[SIR_GLD].mn, SIR_DESC[SIR_GLD].mx);
            return SIR_GLD;
        }
        sir.lfw = (uint8_t)((sir.lfw + (e > 0 ? 1u : 5u - 1u)) % 5u);
        return SIR_LFW;
    case EN_K4:
        if (sir.page == 0u) {
            if (shift) {
                sir.rsnd = clamp(sir.rsnd + (int)e, SIR_DESC[SIR_REV].mn, SIR_DESC[SIR_REV].mx);
                return SIR_REV;
            }
            sir.esnd = clamp(sir.esnd + (int)e, SIR_DESC[SIR_ESN].mn, SIR_DESC[SIR_ESN].mx);
            return SIR_ESN;
        }
        if (shift) {
            sir.gain = clamp(sir.gain + (int)e, SIR_DESC[SIR_GN].mn, SIR_DESC[SIR_GN].mx);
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
    case SIR_GLD:
        if (!sir.gld)
            ax_cpy(v, "OFF", max);
        else {
            ax_int(v, (int32_t)(400.0f / (float)sir.gld + 0.5f));   /* the slide's time constant */
            ax_cat(v, " MS", max);
        }
        return;
    default:
        ax_int(v, (int32_t)sir.gain);
        ax_cat(v, " DB", max);
        return;
    }
}

/* ---- the keymap: 27 bytes, one per key (bit k of the scan), each the
 * key's case on the pad grid, ligne<<4|colonne. The FM-1's keyboard projects in zigzag on five rows —
 * keys 0..5 land on row 0, 6..10 row 1, 11..15 row 2, 16..20 row 3, 21..26 row 4; inside a row the
 * even keys take the low columns, the odd ones the high. Every key HAS a case — but not every key is a pad here: the unit is a DJ tool, and the
 * ISO's kills, the decks' transports, the two sends and Shift keep their duties whatever page is
 * open. The pads are the keys with no other duty, and the fire key stays the fire key (its case,
 * 0x48, kept for the record) */
#define SIR_PM 0xFFu                    /* a key that is no pad */
static const uint8_t SIR_KEYMAP[27] = {
    /* 0..6:  the ISO's four kills (0,2,4,6), deck A's Op1..Op3 (1,3,5) */
    SIR_PM, SIR_PM, SIR_PM, SIR_PM, SIR_PM, SIR_PM, SIR_PM,
    /* 7..10: the first free keys — a white, two blacks, a white: row 1's pads */
    0x11u,  0x19u,  0x12u,  0x1Au,
    /* 11..15: row 2's whites, Op6 (13) and Op7 (15) keeping their decks */
    0x20u,  0x21u,  SIR_PM, 0x22u,  SIR_PM,
    /* 16..20: row 3 — one white, Op8 (17) out, two whites and the free black */
    0x30u,  SIR_PM, 0x31u,  0x32u,  0x3Au,
    /* 21..26: row 4 — two pads, the fire key (22) itself, one pad (23), the sends and Shift */
    0x40u,  0x41u,  SIR_PM, 0x41u,  SIR_PM, SIR_PM,
};

/* a case folds to a pitch: row * 6 + the column compacted (0,1,2 stay, 8,9,A become 3,4,5) —
 * semitones, each case its own note — one case, one sound. A case's
 * sweep, wave and LFO stay the module's: a pad is a pitch, the voice around it is the module's */
static int32_t sir_case_pitch(uint8_t c)
{
    uint32_t row = c >> 4, col = c & 15u;
    return (int32_t)(row * 6u + (col < 3u ? col : col - 5u));
}

/* the keymap read: the held keys scan in key order, the first pad's case pitches the voice. The
 * lowest held key wins. No pad held: -1 */
static int32_t sir_pad_of(uint32_t keys)
{
    uint32_t k;
    for (k = 0; k < 27u; k++) {
        uint8_t c = SIR_KEYMAP[k];
        if (c != SIR_PM && (keys >> k & 1u))
            return sir_case_pitch(c);
    }
    return -1;
}

/* the voice into the program: DUB-BOX's siren, its gate the fire key's LEVEL from sir_ax_keys (the
 * main loop's last scan publishes it there) — a tap held past any scan sounds, no stall can eat it.
 * The pads join the gate the same way: a pad held is a note, its case the pitch, the fire key the
 * module's own. The voice is dry, straight in, plus its two sends: the tape echo's (echo_in, what
 * the FX button's module repeats) and the reverb's (sir_send). hold: it waits out a pause with the
 * rest */
static void siren_render(float *mix, float *cue, uint32_t n, uint8_t hold)
{
    uint32_t i;
    float lrate, es, sg, fc;
    int32_t pad;
    memset(sir_send, 0, sizeof sir_send);       /* the reverb's send: the caller takes what this block carries */
    memset(echo_in, 0, sizeof echo_in);         /* the echo's send, the same */
    pad = sir_pad_of(sir_ax_pads);              /* the keymap, read in the audio path: no stall eats a pad.
                                                 * The pads' bus is the scan on the module's page, zero off it */
    sir.pad = (int8_t)pad;
    sir.on = (uint8_t)(((sir_ax_keys >> SIR_KEY & 1u) || pad >= 0) && 1u);   /* fire key or a pad */
    echo_live = (uint8_t)(sir.on && sir.esnd > 0 && !hold);   /* the tape reads its send this block */
    sir.lev = sir.on ? 127 : 0;
    if (!sir.on || hold) {
        sir.open_prev = 0;                      /* a fresh gate snaps, it does not glide from silence */
        return;
    }
    sg = fm_db2lin((float)sir.gain);
    es = sir.esnd * 0.01f;                      /* what the voice feeds the echo's input */
    lrate = (sir.syn && am_master_set ? am_master / 60.0f * SIR_BEAT[sir.syn - 1u] : sir.lhz);
    sir.lph_inc = sir_hz_inc(lrate);
    if (pad >= 0)                               /* a pad pitches itself; the fire key, the module's row */
        fc = 220.0f * fm_exp2f((float)pad * (1.0f / 12.0f));
    else
        fc = 220.0f * fm_exp2f((float)sir.ton * (1.0f / 12.0f));
    if (fc < 150.0f)
        fc = 150.0f;
    else if (fc > 2000.0f)
        fc = 2000.0f;
    sir.ph_inc = sir_hz_inc(fc);
    if (!sir.open_prev)
        sir.inc_cur = sir.ph_inc;               /* the note-on: the glide starts from the target */
    sir.open_prev = 1u;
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
