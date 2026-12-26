/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the tape echo, DUB-BOX-FM1's, the FX button's module (see echo.h). Main loop except echo_render. */

static const char *const ECH_NAME[NECH] = { "FEEDBACK", "TIME", "TONE", "DRIVE", "WOW", "MODE", "TAIL" };
static const char *const ECH_SYNC_NAMES[] = { "FREE", "1/16 BEAT", "1/8 BEAT", "1/4 BEAT", "1/2 BEAT", "1 BEAT" };
static const float ECH_SYNC_FR[] = { 1.0f / 16.0f, 1.0f / 8.0f, 0.25f, 0.5f, 1.0f };   /* what a division
                                                                                        * of a beat is */

#define ECH_TAPE_LEN 32768u             /* the tape's memory: 743 ms of ring */
#define ECH_MS_MAX 740u                 /* the time's ceiling, the tape's own */
#define ECH_FB_INF 114u                 /* the feedback's 90th share: past it the loop holds, and the
                                         * excess past the hold builds the larsen */
#define ECH_LVL 90                      /* the wet's level, DUB-BOX's boot (no row of its own: the
                                         * repeats answer at their tape's level) */
#define ECH_TAIL_BLOCKS 529             /* ~12 s of turning after the siren went quiet (44100·12/256):
                                         * at the top of the knob's decay the repeats still ring */

typedef struct {
    uint8_t tim, tn;                    /* the echo's time in half-ms (25..150 = 50..300 ms); the repeats'
                                        * tone, semitones up from 200 Hz (75 = OPEN: no damping) */
    uint8_t sat, wow;                   /* the tape's drive, 10..60 = 1.0..6.0; the head's wobble, 0..100 */
    uint8_t syn;                        /* the sync: 0 the knob's ms, 1..5 a division of the playing track's
                                        * beat (1/16, 1/8, 1/4, 1/2, 1) */
    uint8_t pp;                         /* the engine: 0 TAPE (one head, both speakers the same),
                                        * 1 PING PONG (the second head crosses the repeats L/R) */
    int32_t ech;                        /* the loop's feedback, 0..127 %: past the 90th share it holds */
    float wph, fph;                     /* the wow's and the flutter's phase, 0..1 */
    uint32_t w;                         /* the tape's write point */
    int32_t cur;                        /* the gliding read time, samples (the tape's sag) */
    int32_t w0, dw;                     /* the head's offset, Q8 samples, and its ramp across the block */
    float alpha;                        /* the repeats' damping, the tone's one-pole */
    float lp, lp2;                      /* the damping's state, the read's low pass — lp the tape's loop,
                                        * lp2 the ping-pong's (the return that feeds back) */
    float g_cur;                        /* the loop's gain, slewed (the larsen wanders past the hold) */
    uint32_t rnd;                       /* the larsen's wander and the hiss's seed */
    int32_t tail;                       /* the blocks left to turn after the siren went quiet */
} echo_t;

static echo_t echo PLAT_POOL;       /* zeroed at boot as .bss is (the .bss has no room): the defaults go in
                                     * echo_init, called once at boot */
static int16_t ech_tape[ECH_TAPE_LEN] PLAT_POOL;   /* the tape itself, one fixed ring */

static void echo_init(void)
{
    echo.tim = 150;                 /* the defaults, ours where they have one */
    echo.tn = 75;                   /* OPEN: the repeats undamped until a hand asks otherwise */
    echo.ech = 70;                  /* the loop answers four, five times (DUB-BOX's boot: 70 % of loop) */
    echo.sat = 20;                  /* drive 2.0 */
    echo.wow = 35;
    echo.rnd = 0x1234567u;          /* the larsen's seed, DUB-BOX's */
    echo.alpha = 1.0f;              /* OPEN */
}

static const char *echo_row(int r) { return ECH_NAME[r < NECH ? r : 0]; }

static int echo_feedback(void) { return (int)echo.ech; }

static int echo_tone(void) { return (int)echo.tn; }

static int echo_sat_x10(void) { return (int)echo.sat; }

static int echo_wow_x100(void) { return (int)echo.wow; }

static int echo_pp(void) { return (int)echo.pp; }

static int echo_sync(void) { return (int)echo.syn; }

/* the time the tape runs at now, in ms: the knob's when free (and while the playing track carries no
 * tempo), a division of its beat when synced — 1/16 to 1, clamped to the tape's reach */
static int32_t echo_eff_ms(void)
{
    if (echo.syn) {
        int32_t b10 = am_play_bpm10();
        if (b10) {
            float ms = 60000.0f * ECH_SYNC_FR[echo.syn - 1u] / ((float)b10 * 0.1f);
            if (ms < 2.0f)
                ms = 2.0f;
            else if (ms > (float)ECH_MS_MAX)
                ms = (float)ECH_MS_MAX;
            return (int32_t)(ms + 0.5f);
        }
    }
    return (int32_t)echo.tim * 2;
}

static int echo_time_ms(void) { return echo_eff_ms(); }

/* the repeats' damping, the tone's one-pole: a = fc·4.663 in Q15, DUB-BOX's coefficient math
 * (fc·2π/44100) — OPEN leaves the repeats alone */
static void echo_tone_alpha(void)
{
    if (echo.tn >= 75) {
        echo.alpha = 1.0f;
        return;
    }
    {
        float fc = 200.0f * fm_exp2f((float)echo.tn * (1.0f / 12.0f));
        float a = fc * 4.663f;
        if (a > 32600.0f)
            a = 32600.0f;
        else if (a < 512.0f)
            a = 512.0f;
        echo.alpha = a * (1.0f / 32768.0f);
    }
}

/* the loop's gain for a knob value: the knob's own decay below the 90th share, the hold's hair of
 * excess there, the runaway's base past it — DUB-BOX's curve, Q15 numbers carried to the float bus */
static float echo_gain_of(int32_t fb)
{
    if (fb < (int32_t)ECH_FB_INF)
        return (float)fb * (230.0f / 32768.0f);
    return (float)(32768 + 340) * (1.0f / 32768.0f) +
           (float)((fb - (int32_t)ECH_FB_INF) * (3400 - 340)) / ((int32_t)127u - (int32_t)ECH_FB_INF) *
           (1.0f / 32768.0f);
}

/* a knob turned on the echo's menu (the FX page): the row it changed, or -1 (Shift takes K2's second duty: WOW) */
static int echo_turn(int k, int32_t e, int shift)
{
    switch (k) {
    case EN_K1:
        echo.ech = clamp(echo.ech + (int)e, 0, 127);
        return ECH_FB;
    case EN_K2:
        if (shift) {
            echo.wow = (uint8_t)clamp((int)echo.wow + (int)e * 5, 0, 100);   /* sliding, 5 % a step */
            return ECH_WF;
        }
        if (echo.syn) {                              /* synced: the TIME knob walks the divisions */
            echo.syn = (uint8_t)(((int)echo.syn - 1 + ((int)e % 5 + 5) % 5) % 5u + 1u);
            return ECH_TM;
        }
        echo.tim = (uint8_t)clamp((int)echo.tim + (int)e, 25, 150);   /* sliding, 2 ms a step: 50..300 ms */
        return ECH_TM;
    case EN_K3:
        echo.tn = (uint8_t)clamp((int)echo.tn + (int)e, 0, 75);       /* sliding, a semitone a step */
        echo_tone_alpha();
        return ECH_TN;
    case EN_K4:
        if (shift) {                                   /* the engine: TAPE, PING PONG */
            echo.pp ^= 1u;
            return ECH_MD;
        }
        echo.sat = (uint8_t)clamp((int)echo.sat + (int)e, 10, 60);    /* sliding, a tenth a step: 1.0..6.0 */
        return ECH_SAT;
    case EN_ALGO:                                    /* A: the sync, FREE and the five divisions */
        echo.syn = (uint8_t)(((int)echo.syn + ((int)e % 6 + 6) % 6) % 6u);
        return ECH_TM;
    default:
        return -1;
    }
}

/* a number of tenths, as text with the decimal comma: 200 -> "20,0" */
static void ax_tenths(char *v, int32_t t)
{
    char d[12];
    ax_int(v, t / 10);
    ax_cat(v, ",", sizeof d);
    ax_int(d, t % 10);
    ax_cat(v, d, 12);
}

/* a row's value, as text */
static void echo_value(int r, char *v, uint32_t max)
{
    switch (r) {
    case ECH_FB:
        ax_int(v, (int32_t)echo.ech);
        ax_cat(v, " %", max);
        break;
    case ECH_TM:
        if (echo.syn) {
            ax_cpy(v, ECH_SYNC_NAMES[echo.syn], max);
            if (am_play_bpm10()) {
                ax_cat(v, " (", max);
                ax_int(v + ax_len(v), echo_eff_ms());
                ax_cat(v, " MS)", max);
            }
        } else {
            ax_int(v, (int32_t)echo.tim * 2);
            ax_cat(v, " MS", max);
        }
        break;
    case ECH_TN:
        if (echo.tn >= 75)
            ax_cpy(v, "OPEN", max);
        else {
            ax_int(v, (int32_t)(200.0f * fm_exp2f((float)echo.tn * (1.0f / 12.0f)) + 0.5f));
            ax_cat(v, " HZ", max);
        }
        break;
    case ECH_SAT:
        ax_tenths(v, (int32_t)echo.sat);
        ax_cat(v, " X", max);
        break;
    case ECH_WF:
        ax_int(v, (int32_t)echo.wow);
        ax_cat(v, " %", max);
        break;
    case ECH_MD:
        ax_cpy(v, echo.pp ? "PING PONG" : "TAPE", max);
        break;
    default:
        if (echo.ech >= (int32_t)ECH_FB_INF)
            ax_cpy(v, "ENDLESS", max);
        else
            ax_cpy(v, "RINGS OUT", max);
        break;
    }
}

/* per block: the time's glide (the tape's sag), the head's wander ramped across the block, the loop's
 * gain slewed (the larsen's walk past the hold) */
static void ech_block(uint32_t n)
{
    int32_t dl_t = echo_eff_ms() * 441 / 10;        /* ms to frames: the knob's, or the beat's division */
    float dep = (float)echo.wow * 0.01f, w0, w1, t;
    if (dl_t < 64)
        dl_t = 64;                                  /* the wow needs room behind the head */
    if (echo.pp && dl_t > (int32_t)(ECH_TAPE_LEN / 2u - 1u))
        dl_t = (int32_t)(ECH_TAPE_LEN / 2u - 1u);   /* the second head reads two times further: the
                                                     * doubled time stops at half the ring */
    if (dl_t >= (int32_t)ECH_TAPE_LEN)
        dl_t = (int32_t)ECH_TAPE_LEN - 1;
    if (!echo.cur)
        echo.cur = dl_t;
    echo.cur += (dl_t - echo.cur) >> 4;             /* the tape's sag: the time glides */
    if (echo.cur > dl_t - 8 && echo.cur < dl_t + 8)
        echo.cur = dl_t;
    if (echo.cur < 16)
        echo.cur = 16;
    w0 = fm_sinf(echo.wph * 6.2831853f) * 5120.0f * dep +
         fm_sinf(echo.fph * 6.2831853f) * 1024.0f * dep;    /* +- 0.45 ms and +- 0.09 ms, Q8 */
    echo.wph += 0.7f * (float)n * (1.0f / (float)AX_HZ);    /* the wow, 0.7 Hz, and the flutter, 6.3 */
    if (echo.wph >= 1.0f)
        echo.wph -= 1.0f;
    echo.fph += 6.3f * (float)n * (1.0f / (float)AX_HZ);
    if (echo.fph >= 1.0f)
        echo.fph -= 1.0f;
    w1 = fm_sinf(echo.wph * 6.2831853f) * 5120.0f * dep +
         fm_sinf(echo.fph * 6.2831853f) * 1024.0f * dep;
    echo.w0 = (int32_t)w0;
    echo.dw = (int32_t)((w1 - w0) / (float)n);
    t = echo_gain_of(echo.ech);
    if (echo.ech >= (int32_t)ECH_FB_INF) {          /* the larsen's gain wanders, the scream breathes and
                                                     * sometimes dips back before it builds again */
        echo.rnd = echo.rnd * 1664525u + 1013904223u;
        t += (float)((int32_t)(echo.rnd >> 16) - 32768) * (1200.0f / 32768.0f) * (1.0f / 32768.0f);
    }
    echo.g_cur += (t - echo.g_cur) * 0.125f;
}

/* one sample in (the send, driven), the wet out (the tape's return) */
static float ech_step(float in)
{
    int32_t ro, i0;
    float s0, s1, x, fbp, wr;
    ro = (echo.cur << 8) + echo.w0;
    echo.w0 += echo.dw;
    i0 = ro >> 8;                                   /* arithmetic shift: the floor, also under the mark */
    s0 = (float)ech_tape[(echo.w - (uint32_t)i0) & (ECH_TAPE_LEN - 1u)];
    s1 = (float)ech_tape[(echo.w - (uint32_t)i0 - 1u) & (ECH_TAPE_LEN - 1u)];
    x = (s0 + (s1 - s0) * (float)((uint32_t)ro & 255u) * (1.0f / 256.0f)) * (1.0f / 32768.0f);
    echo.lp += (x - echo.lp) * echo.alpha;          /* the repeats' damping */
    fbp = echo.lp - echo.lp * echo.lp * echo.lp * 0.25f;    /* the soft clip: the repeats warm up */
    wr = in + fbp * echo.g_cur;
    if (wr > -6.1e-5f && wr < 6.1e-5f)
        wr = 0.0f;                                  /* the empty tail dies to exact silence */
    if (echo.ech >= (int32_t)ECH_FB_INF) {          /* the larsen's hiss seeds it out of silence */
        echo.rnd = echo.rnd * 1664525u + 1013904223u;
        wr += (float)((int32_t)(echo.rnd >> 26) - 32) * (1.0f / 32768.0f);
    }
    if (wr > 1.0f)
        wr = 1.0f;
    else if (wr < -1.0f)
        wr = -1.0f;
    ech_tape[echo.w & (ECH_TAPE_LEN - 1u)] = (int16_t)(wr * 32767.0f);
    echo.w++;
    return x * 2.0f * ((float)ECH_LVL * (1.0f / 127.0f)) * 0.5f;    /* the wet, the tape's hot x2 halved
                                                                     * to this bus's scale */
}

/* one sample in (the send, driven), the ping-pong's two wets out: the input's echo lands left at T
 * (the first head), the second head — two times further down the same ring — hands it right at 2T,
 * and its return feeds the loop: the repeats walk T, 2T, 3T across the speakers, the decay g a
 * round trip. The loop's damping rides the return (lp2), the soft clip warms it, the larsen's hiss
 * seeds as in the tape's */
static void ech_step_pp(float in, float *ol, float *orv)
{
    int32_t ro, ro2, i0;
    float s0, s1, xl, xr, fbp, wr;
    ro = (echo.cur << 8) + echo.w0;                 /* the first head, the tape's own time */
    echo.w0 += echo.dw;
    ro2 = ro + (echo.cur << 8);                     /* the second: one time further down the band */
    i0 = ro >> 8;                                   /* arithmetic shift: the floor, also under the mark */
    s0 = (float)ech_tape[(echo.w - (uint32_t)i0) & (ECH_TAPE_LEN - 1u)];
    s1 = (float)ech_tape[(echo.w - (uint32_t)i0 - 1u) & (ECH_TAPE_LEN - 1u)];
    xl = (s0 + (s1 - s0) * (float)((uint32_t)ro & 255u) * (1.0f / 256.0f)) * (1.0f / 32768.0f);
    i0 = ro2 >> 8;
    s0 = (float)ech_tape[(echo.w - (uint32_t)i0) & (ECH_TAPE_LEN - 1u)];
    s1 = (float)ech_tape[(echo.w - (uint32_t)i0 - 1u) & (ECH_TAPE_LEN - 1u)];
    xr = (s0 + (s1 - s0) * (float)((uint32_t)ro2 & 255u) * (1.0f / 256.0f)) * (1.0f / 32768.0f);
    echo.lp2 += (xr - echo.lp2) * echo.alpha;       /* the repeats' damping, on what feeds back */
    fbp = echo.lp2 - echo.lp2 * echo.lp2 * echo.lp2 * 0.25f;    /* the soft clip: the repeats warm up */
    wr = in + fbp * echo.g_cur;
    if (wr > -6.1e-5f && wr < 6.1e-5f)
        wr = 0.0f;                                  /* the empty tail dies to exact silence */
    if (echo.ech >= (int32_t)ECH_FB_INF) {          /* the larsen's hiss seeds it out of silence */
        echo.rnd = echo.rnd * 1664525u + 1013904223u;
        wr += (float)((int32_t)(echo.rnd >> 26) - 32) * (1.0f / 32768.0f);
    }
    if (wr > 1.0f)
        wr = 1.0f;
    else if (wr < -1.0f)
        wr = -1.0f;
    ech_tape[echo.w & (ECH_TAPE_LEN - 1u)] = (int16_t)(wr * 32767.0f);
    echo.w++;
    *ol = xl * 2.0f * ((float)ECH_LVL * (1.0f / 127.0f)) * 0.5f;    /* left at T, right at 2T */
    *orv = xr * 2.0f * ((float)ECH_LVL * (1.0f / 127.0f)) * 0.5f;
}

/* the tape into the program and the headphones. hold: it waits out a pause with the rest. The siren's
 * send drives the turn (echo_live): while it sings, the echo answers — no fire gate, no queue — and
 * when it stops, the repeats ring themselves out, the tail's 12 s; past the hold's share of the
 * feedback the tape never rests, the sound-system's endless loop */
static void echo_render(float *mix, float *cue, uint32_t n, uint8_t hold)
{
    uint32_t i;
    float wet;
    if (hold)
        return;
    if (echo_live)
        echo.tail = ECH_TAIL_BLOCKS;
    else if (echo.ech < (int32_t)ECH_FB_INF) {
        if (!echo.tail)
            return;                                 /* the tape rests: nothing turns, nothing sounds */
        echo.tail--;
        if (!echo.tail)
            return;                                 /* and it is over: the rest of the decay stays in the
                                                     * tape, the next send wakes it again */
    }
    ech_block(n);
    if (echo.pp) {
        for (i = 0; i < n; i++) {
            float ol, orv;
            ech_step_pp(echo_in[i] * ((float)echo.sat * 0.1f), &ol, &orv);
            mix[2u * i] += ol;
            mix[2u * i + 1u] += orv;
            cue[2u * i] += ol;
            cue[2u * i + 1u] += orv;
        }
        return;
    }
    for (i = 0; i < n; i++) {
        wet = ech_step(echo_in[i] * ((float)echo.sat * 0.1f));
        mix[2u * i] += wet;
        mix[2u * i + 1u] += wet;
        cue[2u * i] += wet;
        cue[2u * i + 1u] += wet;
    }
}
