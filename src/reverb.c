/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the reverb — a master send, in the spirit of DUBSTATION's: its knobs (ROOM, DAMP, CUTOFF, RESO, DW)
 * and their ranges are DUBSTATION's, and its decay is the one makeIR gives a noise burst: an envelope over the
 * room's seconds, the highs dampening through a one-pole whose coefficient is DAMP over the rate, the whole worth
 * 1.6 of itself. A convolver that size is beyond the FM-1, so the same character comes from a Schroeder bank: per
 * channel four damped combs (the damping one-pole sits in each loop, its coefficient DAMP/rate as makeIR's), two
 * series allpasses, and the return through a resonant low pass at CUTOFF with RESO. The feedback of each comb is
 * set from ROOM as an RT60: g = 10^(-3·len/RT60) — the ring lasts ROOM whatever the comb's length. The two
 * channels' banks are detuned copies of one another, so a mono input comes back wide. The send is momentary: the
 * second-to-last white key feeds the program in while held, the siren's own send (its REVERB knob) sings
 * regardless — the mix itself never passes through, the players' path stays clean unless the key is held. The
 * return lands straight at the master, outside the ISO — the echo's and the reverb's returns do not pass through
 * the kill switches, as in DUBSTATION. DW is the return's level; 0 is off, and the bank skips its work until the
 * knob moves. Idle, the bank rests like the echo's tape: past a room's ring after the last send the work stops,
 * the decay stays in the lines, the next send wakes it. Main loop except
 * reverb_render. */

#define REV_RTL 2400               /* the longest comb, frames (the R bank's is 16 more) */

/* the lengths, frames: the L bank's, then the R bank's (detuned a little, for width) */
static const uint16_t REV_CL[4] = { 1687, 1601, 2053, 2251 };
static const uint16_t REV_CR[4] = { 1710, 1624, 2076, 2274 };
#define REV_AL0 221u                   /* the two allpasses' lengths, a bank */
#define REV_AL1 75u
#define REV_AR0 227u
#define REV_AR1 79u

typedef struct {
    float room;                    /* the RT60, s (0.3..8) */
    float damp;                    /* the highs' damping, Hz (200..16000) */
    float cut, q;                  /* the return's low pass (200..16000 Hz, Q 0.5..8) */
    float dw;                      /* the return's level (0..1.5) */
    uint8_t type;                  /* the kind: 0 ROOM, 1 SPRING */
    biquad_t wb;                   /* the low pass's coefficients */
    volatile uint32_t gen;         /* bumped when a knob moved: the render re-reads */
    uint32_t rgen;
    uint32_t quiet;                /* the silent blocks since the last send: past a room's ring the bank rests */
    float wl[REV_RTL];             /* the two banks' lines: the combs' (both banks live in one pool block) */
    float wr[REV_RTL];
    float al0[REV_AL0], al1[REV_AL1], ar0[REV_AR0], ar1[REV_AR1];
    float alp0[2], alp1[2], arp0[2], arp1[2];   /* the allpasses' read points, a channel each */
    uint16_t il[4], ir[4];         /* the combs' write points */
    uint16_t ia[2][2];             /* the allpasses' write points: bank, stage */
    float fl[4], fr4[4];           /* each comb's damping one-pole, a channel each */
    float hl[4], hr4[4];           /* the spring's loop floor, a one-pole a comb, a channel each */
    float dl0[13], dl1[29];        /* the spring's dispersion, two allpasses on the return, left */
    float dr0[13], dr1[29];        /* ... and right */
    uint16_t idp[2][2];            /* the dispersion's write points: channel, stage */
    float s0[2], s1[2];            /* the return's low pass, a channel each */
} rev_t;

static rev_t rev PLAT_POOL;

static int rev_wet_x100(void) { return (int)(rev.dw * 100.0f + 0.5f); }

static int rev_room_x100(void) { return (int)(rev.room * 100.0f + 0.5f); }

static int rev_type(void) { return (int)rev.type; }

static const char *rev_row(int r)
{
    static const char *const N[NREV] = { "ROOM", "DAMPING", "CUTOFF", "RESO", "DW", "TYPE" };
    return N[r < 0 || r >= NREV ? 0 : r];
}

static void rev_value(int r, char *v, uint32_t max)
{
    switch (r) {
    case REV_ROOM:
        iso_tenths(v, (int32_t)(rev.room * 10.0f + 0.5f));
        ax_cat(v, " S", max);
        break;
    case REV_DAMP:
        ax_int(v, (int32_t)(rev.damp + 0.5f));
        ax_cat(v, " HZ", max);
        break;
    case REV_CUT:
        ax_int(v, (int32_t)(rev.cut + 0.5f));
        ax_cat(v, " HZ", max);
        break;
    case REV_Q:
        iso_tenths(v, (int32_t)(rev.q * 10.0f + 0.5f));
        ax_cat(v, " Q", max);
        break;
    default:
        ax_int(v, (int32_t)(rev.dw * 100.0f + 0.5f));
        ax_cat(v, " %", max);
        break;
    case REV_TYPE:
        ax_cpy(v, rev.type ? "SPRING" : "ROOM", max);
        break;
    }
}

void rev_init(void)
{
    memset(&rev, 0, sizeof rev);
    rev.room = 2.2f;               /* DUBSTATION's defaults */
    rev.damp = 8000.0f;
    rev.cut = 2230.0f;
    rev.q = 2.0f;
    rev.dw = 0.8f;                 /* DUBSTATION's 0.8: the return is on at boot, the sends mean something;
                                    * 0 is off, and the bank skips its work until the knob moves off it */
    rev.rgen = 1u;                 /* the boot's coefficients are still to compute (rev_lp): the render sees
                                    * rgen != gen once and runs it — without this the return sat at zero
                                    * until a reverb knob moved, every boot, the DW 80% a lie */
}

/* a knob on the reverb's page: K1 ROOM (Shift+K1 the kind: ROOM, SPRING), K2 DAMP, K3 CUTOFF, K4 RESO,
 * Shift+K2 DW. ROOM, DAMP and CUTOFF slide a quarter octave a detent, RESO a tenth, DW five per cent. The
 * row it moved, or -1 */
static int rev_turn(int k, int32_t e, int shift)
{
    int r = -1;
    switch (k) {
    case EN_K1:
        if (shift) {                               /* the kind: the spring's states start from zero, no old
                                                    * ring carried into the new wire */
            rev.type ^= 1u;
            memset(rev.hl, 0, sizeof rev.hl);
            memset(rev.hr4, 0, sizeof rev.hr4);
            memset(rev.dl0, 0, sizeof rev.dl0);
            memset(rev.dl1, 0, sizeof rev.dl1);
            memset(rev.dr0, 0, sizeof rev.dr0);
            memset(rev.dr1, 0, sizeof rev.dr1);
            memset(rev.idp, 0, sizeof rev.idp);
            r = REV_TYPE;
            break;
        }
        rev.room = fm_clampf(rev.room * fm_exp2f((float)e * 0.25f), 0.3f, 8.0f);
        r = REV_ROOM;
        break;
    case EN_K2:
        if (shift) {
            rev.dw = fm_clampf(rev.dw + (float)e * 0.05f, 0.0f, 1.5f);
            r = REV_DW;
            break;
        }
        rev.damp = fm_clampf(rev.damp * fm_exp2f((float)e * 0.25f), 200.0f, 16000.0f);
        r = REV_DAMP;
        break;
    case EN_K3:
        rev.cut = fm_clampf(rev.cut * fm_exp2f((float)e * 0.25f), 200.0f, 16000.0f);
        r = REV_CUT;
        break;
    case EN_K4:
        rev.q = fm_clampf(rev.q + (float)e * 0.1f, 0.5f, 8.0f);
        r = REV_Q;
        break;
    }
    if (r >= 0)
        rev.gen++;                 /* the render re-reads what moved */
    return r;
}

/* the return's low pass, RBJ's cookbook (the deck's filter does the same) */
static void rev_lp(biquad_t *b, float fc, float q)
{
    float w0 = 6.2831853f * fc / (float)AX_HZ, cw = fm_cosf(w0), sw = fm_sinf(w0);
    float alpha = sw * 0.5f / q, a0 = 1.0f + alpha, t = (1.0f - cw) * 0.5f;
    b->b0 = t / a0;
    b->b1 = (1.0f - cw) / a0;
    b->b2 = t / a0;
    b->a1 = -2.0f * cw / a0;
    b->a2 = (1.0f - alpha) / a0;
}

/* the send's reverb, into the mix: the send is what the reverb key held (the program, half mono'd) plus the
 * siren's own send — the mix itself never comes in, the players' path stays clean unless the key is held; the
 * return is added, wet, straight to the master. hold: it waits out a pause. Idle, the bank rests like the echo's
 * tape: the ring lasts ROOM past the last send, then the work stops — the decay stays in the lines, the next
 * send wakes it */
static void reverb_render(float *mix, const float *send, uint32_t n, uint8_t hold)
{
    uint32_t i, j;
    float g[4], a, wb[5], wet;
    if (rev.dw <= 0.0f || hold)
        return;                                /* off, or frozen with the rest during a pause */
    {   /* anything sent this block? nothing, and past a room's ring since the last: the bank rests */
        for (j = 0; j < n; j++)
            if (send[j] != 0.0f)
                break;
        if (j == n) {
            if (rev.quiet >= (uint32_t)(rev.room * (float)AX_HZ / (float)n) + 1u)
                return;                            /* the ring's ROOM (an RT60) is out, in blocks of n */
            rev.quiet++;
        } else
            rev.quiet = 0;
    }
    if (rev.rgen != rev.gen) {                 /* a knob moved: the low pass's coefficients, once */
        rev_lp(&rev.wb, rev.cut, rev.q);
        rev.rgen = rev.gen;
    }
    wb[0] = rev.wb.b0; wb[1] = rev.wb.b1; wb[2] = rev.wb.b2; wb[3] = rev.wb.a1; wb[4] = rev.wb.a2;
    a = fm_clampf(rev.damp / (float)AX_HZ, 0.0f, 0.98f);       /* the damping one-pole, makeIR's coefficient */
    for (i = 0; i < 4u; i++) {
        float len = (float)REV_CL[i] / (float)AX_HZ;
        g[i] = fm_expf(-6.9078f * len / rev.room);             /* 10^(-3·len/RT60): the ring lasts ROOM */
    }
    /* the wet's return, staged against the bank's build-up. The bank's steady gain is 0.5·Σ1/(1-g) —
     * x26 the send at ROOM 2.2, x110 at ROOM 8 on sustained bass — and the old code ran the return at
     * that raw gain, unlimited: the mix's shaper ate everything, the "saturation" a hot ROOM brought,
     * the echo drowned under it for ROOM seconds after every fire. Half the build-up is divided back
     * out, then 0.45 of that again — the first staging (0.25) left the return at ~x2.6 the send on
     * sustained bass and ~x0.3 on the beats' transients, under the return's low pass: a reverb the
     * room barely answered (1.3.0 raised it, the user's unit answered too quietly). The decks' bass
     * lands at ~x4.7 the send whatever ROOM, a hit's first ring ~x0.6, and the return passes its own
     * soft knee — the tape's: a swept siren's tail keeps its ring, a hot bass build-up rounds itself
     * off inside the reverb instead of railing the program. g sets the decay, this only the level */
    wet = rev.dw * 1.6f * 0.45f * ((1.0f - g[0]) + (1.0f - g[1]) + (1.0f - g[2]) + (1.0f - g[3]));
    for (j = 0; j < n; j++) {
        float in = send ? send[j] : 0.0f;      /* the send only: the mix is this function's landing bus, never
                                                * its input */
        {   /* the two banks, one sample each: four damped combs, two allpasses, the low pass */
            float out[2] = { 0.0f, 0.0f };
            uint32_t b;
            for (b = 0; b < 2u; b++) {
                const uint16_t *cl = b ? REV_CR : REV_CL;
                uint16_t *wp = b ? rev.ir : rev.il;
                float *line = b ? rev.wr : rev.wl;
                float *fs = b ? rev.fr4 : rev.fl;
                float acc = 0.0f;
                uint32_t c;
            for (c = 0; c < 4u; c++) {
                uint16_t len = cl[c], *ip = &wp[c];
                float y = line[*ip];
                fs[c] += a * (y - fs[c]);                  /* the highs die first, makeIR's way */
                if (rev.type) {                            /* SPRING: the loop's floor drops out — the lows
                                                            * do not recirculate, the twang keeps the middle */
                    float *hs = b ? rev.hr4 : rev.hl;
                    hs[c] += (fs[c] - hs[c]) * (1.0f / 24.0f);   /* a one-pole at ~300 Hz under the tone */
                    line[*ip] = in + (fs[c] - hs[c]) * g[c];
                } else
                    line[*ip] = in + fs[c] * g[c];
                if (++*ip >= len)
                    *ip = 0;
                acc += y;
            }
                acc *= 0.5f;                                   /* four combs sum: the RMS comes back to the send's */
                for (c = 0; c < 2u; c++) {                     /* the two series allpasses, Schroeder's */
                    uint16_t len = b ? (c ? REV_AR1 : REV_AR0) : (c ? REV_AL1 : REV_AL0);
                    float *line2 = b ? (c ? rev.ar1 : rev.ar0) : (c ? rev.al1 : rev.al0);
                    uint16_t *ip = &rev.ia[b][c];
                    float y = line2[*ip], o = y - 0.5f * acc;
                    line2[*ip] = acc + 0.5f * y;
                    if (++*ip >= len)
                        *ip = 0;
                    acc = o;
                }
                if (rev.type) {                                /* the spring's chirp: two short allpasses more,
                                                                * the highs arriving a beat late — the wire's
                                                                * dispersion */
                    for (c = 0; c < 2u; c++) {
                        float *ln = b ? (c ? rev.dr1 : rev.dr0) : (c ? rev.dl1 : rev.dl0);
                        uint16_t len = c ? 29u : 13u, *ip = &rev.idp[b][c];
                        float y = ln[*ip], o = y - 0.5f * acc;
                        ln[*ip] = acc + 0.5f * y;
                        if (++*ip >= len)
                            *ip = 0;
                        acc = o;
                    }
                }
                out[b] = acc;
            }
            mix[2u * j] += deck_biquad(wb[0], wb[1], wb[2], wb[3], wb[4], 1.2f * fm_tanhf(out[0] * wet * (1.0f / 1.2f)), &rev.s0[0], &rev.s0[1]);
            mix[2u * j + 1u] += deck_biquad(wb[0], wb[1], wb[2], wb[3], wb[4], 1.2f * fm_tanhf(out[1] * wet * (1.0f / 1.2f)), &rev.s1[0], &rev.s1[1]);
        }
    }
}
