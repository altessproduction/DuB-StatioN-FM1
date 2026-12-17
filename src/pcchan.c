/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the computer's channel — the decks' own tone for the port in COMPUTER mode. While the computer
 * plays, the HOME page's four knobs are the channel's: K1 the volume (the decks' audio taper, 0..100), K2 the LOW
 * shelf (250 Hz, +-12 dB), K3 the HIGH shelf (4 kHz, +-12 dB), K4 the DJ filter (-16..16: low pass .. bypass ..
 * high pass, the deck's own sweep and Q). The sound enters the players' bus before the ISO — the kill switches
 * still act on it, the siren and the FX returns land after it — and the meter reads what the channel lets
 * through: its peaks, the bar falling behind them, the tick held half a second then gone. The shelf math is
 * deck.c's own deck_shelf, the filter's the deck's own mapping, so the computer channel sounds like a deck.
 * Main loop except pc_block. */

typedef struct {
    uint8_t eq_on, flt;                    /* the shelves' on, and the filter: 0 off, 1 low pass, 2 high pass */
    biquad_t eq_lo, eq_hi, flt_b;          /* the shelves' and the filter's coefficients */
    float s_lo[2][2], s_hi[2][2], s_flt[2][2];   /* the biquads' state, a channel each */
    volatile float vol;                    /* the fader as the taper makes it, 0..1 */
    float f_vol;                           /* as the render applies it (it glides, as a deck's does) */
    int8_t a_lo, a_hi, a_filt;             /* what the coefficients were made from */
    uint8_t a_fader;                       /* ... and the fader */
    volatile int32_t lvl[2], pk[2];        /* the meter: the bar's level and the peak, per-mille of full scale */
    uint32_t pk_hold;                      /* the peak's hold, blocks */
} pcchan_t;

static pcchan_t pc PLAT_POOL;

/* the channel's values, as the knobs and the fader left them: the taper and the coefficients are made here, once
 * a value changed (the decks' tone() runs on a turn, this runs on the main loop's pass that saw it) */
static void pc_hands(uint8_t fader, int8_t lo, int8_t hi, int8_t filt)
{
    uint32_t f = plat_lock();
    if (fader != pc.a_fader) {
        float v = (float)fader * 0.01f;
        pc.vol = v * v;                    /* an audio taper: the top of the travel is where it acts */
        pc.a_fader = fader;
    }
    if (lo != pc.a_lo || hi != pc.a_hi || filt != pc.a_filt) {
        float knob = (float)filt / 16.0f;  /* the deck's DJ filter: -1 .. 1, a dead zone around 0 */
        uint8_t mode = knob > -0.04f && knob < 0.04f ? 0u : (knob < 0.0f ? 1u : 2u);
        if (mode != pc.flt) {
            memset(pc.s_flt, 0, sizeof pc.s_flt);
            pc.flt = mode;
        }
        if (lo == 0 && hi == 0) {
            pc.eq_on = 0;
        } else {
            biquad_t b;
            pc.eq_on = 1;
            deck_shelf(&b, (float)lo, 0);
            pc.eq_lo.b0 = b.b0, pc.eq_lo.b1 = b.b1, pc.eq_lo.b2 = b.b2, pc.eq_lo.a1 = b.a1, pc.eq_lo.a2 = b.a2;
            deck_shelf(&b, (float)hi, 1);
            pc.eq_hi.b0 = b.b0, pc.eq_hi.b1 = b.b1, pc.eq_hi.b2 = b.b2, pc.eq_hi.a1 = b.a1, pc.eq_hi.a2 = b.a2;
        }
        if (mode) {
            float fc = knob < 0.0f ? 200.0f * fm_powf(100.0f, 1.0f + knob) : 20.0f * fm_powf(400.0f, knob);
            float w0 = FM_TWO_PI * fc / (float)AX_HZ, cw = fm_cosf(w0), sw = fm_sinf(w0);
            float alpha = 0.70710678f * sw, a0 = 1.0f + alpha, t = mode == 1u ? (1.0f - cw) * 0.5f : (1.0f + cw) * 0.5f;
            pc.flt_b.b0 = t / a0;
            pc.flt_b.b1 = (mode == 1u ? 1.0f - cw : -(1.0f + cw)) / a0;
            pc.flt_b.b2 = t / a0;
            pc.flt_b.a1 = -2.0f * cw / a0;
            pc.flt_b.a2 = (1.0f - alpha) / a0;
        }
        pc.a_lo = lo, pc.a_hi = hi, pc.a_filt = filt;
    }
    plat_unlock(f);
}

/* the computer's 24-bit stereo in, through the fader, the shelves and the filter, added to the players' bus; the
 * meter's peaks taken after it all (the bar jumps to a block's peak and falls, about a second of full travel; the
 * peak holds half a second, then falls). base is the COMPUTER row's gain as sent */
static void pc_block(const int32_t *in, float *mix, uint32_t n, float base)
{
    uint32_t i;
    float fvol = pc.f_vol;
    int eq = pc.eq_on, flt = pc.flt;
    float lo_b0 = pc.eq_lo.b0, lo_b1 = pc.eq_lo.b1, lo_b2 = pc.eq_lo.b2, lo_a1 = pc.eq_lo.a1, lo_a2 = pc.eq_lo.a2;
    float hi_b0 = pc.eq_hi.b0, hi_b1 = pc.eq_hi.b1, hi_b2 = pc.eq_hi.b2, hi_a1 = pc.eq_hi.a1, hi_a2 = pc.eq_hi.a2;
    float fb0 = pc.flt_b.b0, fb1 = pc.flt_b.b1, fb2 = pc.flt_b.b2, fa1 = pc.flt_b.a1, fa2 = pc.flt_b.a2;
    float p0 = 0.0f, p1 = 0.0f;
    for (i = 0; i < n; i++) {
        float l, r;
        fvol += 0.002f * (pc.vol - fvol);
        l = (float)in[2u * i] * base * fvol;
        r = (float)in[2u * i + 1u] * base * fvol;
        if (eq) {
            float y = deck_biquad(lo_b0, lo_b1, lo_b2, lo_a1, lo_a2, l, &pc.s_lo[0][0], &pc.s_lo[0][1]);
            l = deck_biquad(hi_b0, hi_b1, hi_b2, hi_a1, hi_a2, y, &pc.s_hi[0][0], &pc.s_hi[0][1]);
            y = deck_biquad(lo_b0, lo_b1, lo_b2, lo_a1, lo_a2, r, &pc.s_lo[1][0], &pc.s_lo[1][1]);
            r = deck_biquad(hi_b0, hi_b1, hi_b2, hi_a1, hi_a2, y, &pc.s_hi[1][0], &pc.s_hi[1][1]);
        }
        if (flt) {
            l = deck_biquad(fb0, fb1, fb2, fa1, fa2, l, &pc.s_flt[0][0], &pc.s_flt[0][1]);
            r = deck_biquad(fb0, fb1, fb2, fa1, fa2, r, &pc.s_flt[1][0], &pc.s_flt[1][1]);
        }
        mix[2u * i] += l;
        mix[2u * i + 1u] += r;
        l = fm_fabsf(l);
        if (l > p0)
            p0 = l;
        r = fm_fabsf(r);
        if (r > p1)
            p1 = r;
    }
    pc.f_vol = fvol;
    {   /* the meter's ballistics, per-mille of full scale: the bar's fall is about a second, the peak's hold
         * half a second and its fall a fifth of that */
        int32_t b[2];
        b[0] = (int32_t)(p0 * 1000.0f + 0.5f);
        b[1] = (int32_t)(p1 * 1000.0f + 0.5f);
        for (i = 0; i < 2u; i++) {
            int32_t v = pc.lvl[i], p = pc.pk[i];
            v = b[i] > v ? b[i] : v - 6;
            pc.lvl[i] = v < 0 ? 0 : v;
            if (b[i] > p) {
                pc.pk[i] = b[i];
                pc.pk_hold = 0;
            } else if (pc.pk_hold > 86u) {
                p -= 30;
                pc.pk[i] = p < 0 ? 0 : p;
            } else {
                pc.pk_hold++;
            }
        }
    }
}

static int pc_lvl(int ch)
{
    return pc.lvl[ch < 0 || ch > 1 ? 0 : ch];
}

static int pc_peak(int ch)
{
    return pc.pk[ch < 0 || ch > 1 ? 0 : ch];
}
