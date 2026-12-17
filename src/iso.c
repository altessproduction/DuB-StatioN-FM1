/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the ISO filter — four true bands, a kill switch each, the same split DUBSTATION makes. The formulas
 * are DUBSTATION's, carried over as they are:
 *
 * The signal is cut in four bands around the centres SUB < BASS < MID < TOP, the edges at the geometric midpoint
 * between two neighbouring centres (a centre is clamped to 0.8 of its right neighbour's, as applyKills does). Each
 * edge is a Linkwitz-Riley pair: two 12 dB/oct Butterworth biquads cascaded. A LR pair sums with its complement to
 * exactly a second-order allpass, so each band carries allpass compensations for the edges it does not own — SUB
 * takes AP@E1·AP@E2, BASS AP@E2 — and the sum of the four bands is mathematically flat at neutral settings: the
 * output is exactly the source, with no colouring. Each band owns its own edge nodes, so its RESO (0..10, added to
 * the Butterworth 0.707: the "singing kill") is its own; the compensating allpasses keep Q 0.707 whatever the RESO.
 * When a band is killed, only the live band facing its zone gets its edge stiffened (two more biquads on that edge,
 * 24 -> 48 dB/oct, plain Butterworth: slope, no stacked resonance), and every other live band takes one allpass of
 * the stiffened edge (phase(LP4) = phase(HP4) = phase(AP2), so the pairs facing a live edge stay complementary and
 * the curve stays flat outside the kill). A killed band keeps its plain chain: its gain is zero anyway. Each band
 * ends with its parametric EQ, a bell centred on its FREQ (Q follows the band's RESO, 0 dB is exactly off), then
 * its VOL (10^(dB/20); the cut is 0 exactly, ramped one pole, ~8 ms into the cut and ~20 ms out: the kill stays
 * hard and does not click).
 *
 * Knobs (DUBSTATION's ranges): VOL -60..+6 dB (the bottom stop is the band gone), FREQ log in the band's span
 * (SUB 30..120, BASS 100..500, MID 500..4000, TOP 2000..16000, a semitone a detent), RESO 0..10, EQ -15..+15 dB.
 *
 * At neutral settings the whole split is skipped: the sum being exactly the source, the filter costs nothing until
 * a knob or a kill leaves neutrality (the screen draws the curve either way). Main loop except iso_render. */

#define ISO_BUTTER 0.70710678f                 /* the Butterworth base Q the RESO is added to */

#define ISD_LP 0u                              /* the stage kinds, and the edge they sit on, in one byte */
#define ISD_HP 1u
#define ISD_AP 2u                              /* an allpass: its Q stays 0.707 whatever the RESO */
#define ISD_BEL 3u                             /* the band's bell, at its centre */
#define ISD_D(kind, edge) ((uint8_t)((kind) << 2 | (edge)))
#define ISD_KIND(d) ((uint8_t)((d) >> 2))
#define ISD_EDGE(d) ((uint8_t)((d) & 3u))

/* the band's base chain: the edge biquads, then the bell (the compensations of the edges it does not own) */
static const uint8_t ISO_BASE[ISO_BANDS][7] = {
    { ISD_D(ISD_LP, 0), ISD_D(ISD_LP, 0), ISD_D(ISD_AP, 1), ISD_D(ISD_AP, 2), ISD_D(ISD_BEL, 0), 0xFFu, 0xFFu },
    { ISD_D(ISD_HP, 0), ISD_D(ISD_HP, 0), ISD_D(ISD_LP, 1), ISD_D(ISD_LP, 1), ISD_D(ISD_AP, 2), ISD_D(ISD_BEL, 0), 0xFFu },
    { ISD_D(ISD_HP, 0), ISD_D(ISD_HP, 0), ISD_D(ISD_HP, 1), ISD_D(ISD_HP, 1), ISD_D(ISD_LP, 2), ISD_D(ISD_LP, 2), ISD_D(ISD_BEL, 0) },
    { ISD_D(ISD_HP, 0), ISD_D(ISD_HP, 0), ISD_D(ISD_HP, 1), ISD_D(ISD_HP, 1), ISD_D(ISD_HP, 2), ISD_D(ISD_HP, 2), ISD_D(ISD_BEL, 0) }
};
static const uint8_t ISO_NBASE[ISO_BANDS] = { 5, 6, 7, 7 };
static const char *const ISO_NAME[ISO_BANDS] = { "SUB", "BASS", "MID", "TOP" };
static const float ISO_DEF[ISO_BANDS] = { 60.0f, 200.0f, 1200.0f, 6500.0f };
static const float ISO_FLO[ISO_BANDS] = { 30.0f, 100.0f, 500.0f, 2000.0f };
static const float ISO_FHI[ISO_BANDS] = { 120.0f, 500.0f, 4000.0f, 16000.0f };
#define ISO_NST 13                             /* the longest chain: TOP with its three edges stiffened */

typedef struct {
    volatile float c[ISO_BANDS];               /* the centres, Hz */
    volatile float v[ISO_BANDS];               /* the band volumes, dB (-60..+6, the bottom stop is gone) */
    volatile float q[ISO_BANDS];               /* the RESO, 0..10, each band its own */
    volatile float e[ISO_BANDS];               /* the bells' gains, dB (-15..+15) */
    volatile uint8_t kill;                     /* bit i: band i is cut */
    volatile uint8_t flat;                     /* 1: nothing killed, every knob at zero (the render skips) */
    volatile uint32_t gen;                     /* bumped at every apply: the render re-reads when it moved */
    volatile biquad_t cb[ISO_BANDS][ISO_NST];  /* the coefficients, in chain order, written whole under the lock */
    volatile uint8_t napp[ISO_BANDS];          /* the appended stages' count, per band */
    float g[ISO_BANDS];                        /* the gains the render applies now (they glide) */
    float s[ISO_BANDS][ISO_NST][2][2];         /* the biquads' states: band, stage, channel, s1 s2 */
    /* the render's snapshot (the render reads what apply wrote, whole: nothing half-turned) */
    biquad_t rb[ISO_BANDS][ISO_NST];
    uint8_t rnapp[ISO_BANDS];
    uint32_t rgen;
} iso_t;

static iso_t iso PLAT_POOL;

/* one RBJ biquad, the cookbook's way, everything divided by a0 (the deck's shelves do the same). kind: ISD_*;
 * edge: 0..2 (the bell ignores it). The allpass keeps its Q whatever is handed in */
static void iso_bq(biquad_t *b, uint8_t d, float f, float q, float gain_db)
{
    float w0 = 6.2831853f * f / (float)AX_HZ, cw = fm_cosf(w0), sw = fm_sinf(w0), a0;
    float alpha, A = fm_expf(gain_db * 0.0575626f);
    float b0, b1, b2, a1, a2;
    switch (ISD_KIND(d)) {
    case ISD_LP:
        alpha = sw * 0.5f / q;
        b0 = (1.0f - cw) * 0.5f; b1 = 1.0f - cw; b2 = b0;
        a0 = 1.0f + alpha; a1 = -2.0f * cw; a2 = 1.0f - alpha;
        break;
    case ISD_HP:
        alpha = sw * 0.5f / q;
        b0 = (1.0f + cw) * 0.5f; b1 = -(1.0f + cw); b2 = b0;
        a0 = 1.0f + alpha; a1 = -2.0f * cw; a2 = 1.0f - alpha;
        break;
    case ISD_AP:
        alpha = sw * 0.5f / ISO_BUTTER;
        b0 = 1.0f - alpha; b1 = -2.0f * cw; b2 = 1.0f + alpha;
        a0 = 1.0f + alpha; a1 = -2.0f * cw; a2 = 1.0f - alpha;
        break;
    default:                                     /* the bell (peaking): 0 dB is exactly transparent */
        alpha = sw * 0.5f / q;
        b0 = 1.0f + alpha * A; b1 = -2.0f * cw; b2 = 1.0f - alpha * A;
        a0 = 1.0f + alpha / A; a1 = -2.0f * cw; a2 = 1.0f - alpha / A;
        break;
    }
    b->b0 = b0 / a0;
    b->b1 = b1 / a0;
    b->b2 = b2 / a0;
    b->a1 = a1 / a0;
    b->a2 = a2 / a0;
}

/* the coefficients of one band's one stage, from the design byte and the band's own settings */
static void iso_stage_bq(biquad_t *b, uint8_t d, const float *c, const float *ed, uint32_t i)
{
    switch (ISD_KIND(d)) {
    case ISD_LP:
        iso_bq(b, d, ed[ISD_EDGE(d)], ISO_BUTTER + iso.q[i], 0.0f);
        break;
    case ISD_HP:
        iso_bq(b, d, ed[ISD_EDGE(d)], ISO_BUTTER + iso.q[i], 0.0f);
        break;
    case ISD_AP:
        iso_bq(b, d, ed[ISD_EDGE(d)], ISO_BUTTER, 0.0f);
        break;
    default:
        iso_bq(b, d, c[i], ISO_BUTTER + iso.q[i], iso.e[i]);
        break;
    }
}

/* the coefficients and the chains, whole, from the knobs and the kills (a knob turn or a kill switch) */
static void iso_apply(void)
{
    uint32_t f = plat_lock(), i, e, k;
    float c[ISO_BANDS], ed[3];
    for (i = 0; i < ISO_BANDS; i++)
        c[i] = iso.c[i];
    for (i = 0; i + 1u < ISO_BANDS; i++)         /* the centres keep their order, as applyKills clamps them */
        if (c[i] > c[i + 1u] * 0.8f)
            c[i] = c[i + 1u] * 0.8f;
    ed[0] = fm_sqrtf(c[0] * c[1]);
    ed[1] = fm_sqrtf(c[1] * c[2]);
    ed[2] = fm_sqrtf(c[2] * c[3]);
    for (i = 0; i < ISO_BANDS; i++) {            /* each band: its base chain, then what the kills append */
        for (k = 0; k < ISO_NBASE[i]; k++)
            iso_stage_bq((biquad_t *)&iso.cb[i][k], ISO_BASE[i][k], c, ed, i);
        e = 0;
        if (!(iso.kill >> i & 1u)) {             /* a live band: the edges that face a killed zone */
            uint8_t n = 0;
            for (e = 0; e < 3u; e++) {
                uint8_t bl = !(iso.kill >> e & 1u), ab = !(iso.kill >> (e + 1u) & 1u);
                if (bl == ab)
                    continue;
                if (bl) {                        /* the band above the edge is cut: the one below stiffens */
                    if (i == e) {
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_LP, e), c, ed, i);
                        n++;
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_LP, e), c, ed, i);
                        n++;
                    } else {
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_AP, e), c, ed, i);
                        n++;
                    }
                } else {                         /* the band below is cut: the one above stiffens */
                    if (i == e + 1u) {
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_HP, e), c, ed, i);
                        n++;
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_HP, e), c, ed, i);
                        n++;
                    } else {
                        iso_stage_bq((biquad_t *)&iso.cb[i][ISO_NBASE[i] + n], ISD_D(ISD_AP, e), c, ed, i);
                        n++;
                    }
                }
            }
            iso.napp[i] = n;
        } else
            iso.napp[i] = 0;                     /* a cut band keeps its plain chain: its gain is zero anyway */
        {   /* the stages past the base are new: their states start from zero, no thump from an old history */
            uint32_t s, ch;
            for (s = ISO_NBASE[i]; s < ISO_NBASE[i] + iso.napp[i]; s++)
                for (ch = 0; ch < 2u; ch++) {
                    iso.s[i][s][ch][0] = 0.0f;
                    iso.s[i][s][ch][1] = 0.0f;
                }
        }
    }
    iso.gen++;
    plat_unlock(f);
    {   /* flat: nothing killed and every knob at zero — the split's sum is then exactly the source */
        uint8_t fl = iso.kill ? 0u : 1u;
        for (i = 0; i < ISO_BANDS && fl; i++)
            if (iso.v[i] != 0.0f || iso.q[i] != 0.0f || iso.e[i] != 0.0f)
                fl = 0;
        iso.flat = fl;
    }
}

static uint8_t iso_neutral(void) { return iso.flat; }

/* the centres as they apply: ordered, each clamped to 0.8 of its right neighbour (the screen's edges come from
 * these) */
static void iso_centers_hz(float *c)
{
    uint32_t i;
    for (i = 0; i < ISO_BANDS; i++)
        c[i] = iso.c[i];
    for (i = 0; i + 1u < ISO_BANDS; i++)
        if (c[i] > c[i + 1u] * 0.8f)
            c[i] = c[i + 1u] * 0.8f;
}

static uint8_t iso_killed(uint32_t i) { return i < ISO_BANDS ? iso.kill >> i & 1u : 0u; }

static uint32_t iso_killbits(void) { return iso.kill; }

static const char *iso_band_name(uint32_t i) { return ISO_NAME[i < ISO_BANDS ? i : 0]; }

static const char *iso_page_name(int page)
{
    switch (page) {
    case ISO_V: return "VOLUME";
    case ISO_F: return "CUTOFF";
    case ISO_Q: return "RESO";
    default: return "EQ";
    }
}

void iso_init(void)
{
    uint32_t i;
    memset(&iso, 0, sizeof iso);
    for (i = 0; i < ISO_BANDS; i++) {
        iso.c[i] = ISO_DEF[i];
        iso.g[i] = 1.0f;
    }
    iso_apply();
}

/* the kill switch: the band toggles, the chains are rebuilt; the new state comes back (the caller speaks) */
static uint8_t iso_kill(uint32_t i)
{
    if (i >= ISO_BANDS)
        return 0;
    iso.kill ^= 1u << i;
    iso_apply();
    return iso.kill >> i & 1u;
}

/* a knob on one of the four ISO pages: page is ISO_V/F/Q/E, k is EN_K1..EN_K4 (band k - EN_K1).
 * VOL slides 1 dB a detent, FREQ a semitone a detent in the band's span, RESO a tenth, EQ 1 dB. The band it
 * moved, or -1 */
static int iso_turn(int page, int k, int32_t e)
{
    int i = k - EN_K1;
    if (i < 0 || i >= (int)ISO_BANDS)
        return -1;
    switch (page) {
    case ISO_V:
        iso.v[i] = fm_clampf(iso.v[i] + (float)e, -60.0f, 6.0f);
        break;
    case ISO_F:
        iso.c[i] = fm_clampf(iso.c[i] * fm_exp2f((float)e * (1.0f / 12.0f)), ISO_FLO[i], ISO_FHI[i]);
        break;
    case ISO_Q:
        iso.q[i] = fm_clampf(iso.q[i] + (float)e * 0.1f, 0.0f, 10.0f);
        break;
    default:
        iso.e[i] = fm_clampf(iso.e[i] + (float)e, -15.0f, 15.0f);
        break;
    }
    iso_apply();
    return i;
}

/* a number of tenths, as text with the decimal comma (the siren's values do the same) */
static void iso_tenths(char *v, int32_t t)
{
    char d[12];
    ax_int(v, t / 10);
    ax_cat(v, ",", sizeof d);
    ax_int(d, t % 10);
    ax_cat(v, d, 12);
}

static void iso_value(int page, uint32_t i, char *v, uint32_t max)
{
    if (i >= ISO_BANDS)
        i = 0;
    switch (page) {
    case ISO_V:
        if (iso.v[i] <= -59.0f)
            ax_cpy(v, "INF", max);            /* the band is gone: DUBSTATION's minus infinity */
        else {
            ax_int(v, (int32_t)(iso.v[i] >= 0.0f ? iso.v[i] + 0.5f : iso.v[i] - 0.5f));
            ax_cat(v, " DB", max);
        }
        break;
    case ISO_F:
        if (iso.c[i] >= 1000.0f) {
            iso_tenths(v, (int32_t)(iso.c[i] * 0.01f + 0.5f));
            ax_cat(v, " KHZ", max);
        } else {
            ax_int(v, (int32_t)(iso.c[i] + 0.5f));
            ax_cat(v, " HZ", max);
        }
        break;
    case ISO_Q:
        iso_tenths(v, (int32_t)(iso.q[i] * 10.0f + 0.5f));
        ax_cat(v, " Q", max);
        break;
    default:
        if (iso.e[i] == 0.0f)
            ax_cpy(v, "OFF", max);
        else {
            ax_int(v, (int32_t)(iso.e[i] >= 0.0f ? iso.e[i] + 0.5f : iso.e[i] - 0.5f));
            ax_cat(v, " DB", max);
        }
        break;
    }
}

/* ---- the render: the players' bus, in place ---- */

static void iso_render(float *mix, uint32_t n)
{
    uint32_t i, j;
    const biquad_t (*b)[ISO_NST];
    if (iso.flat)
        return;                                  /* nothing killed, every knob at zero: the sum is the source */
    if (iso.rgen != iso.gen) {                   /* the coefficients moved: read them whole */
        memcpy(iso.rb, (const void *)iso.cb, sizeof iso.rb);
        memcpy(iso.rnapp, (const void *)iso.napp, sizeof iso.rnapp);
        iso.rgen = iso.gen;
    }
    b = iso.rb;
    for (j = 0; j < n; j++) {
        float l = mix[2u * j], r = mix[2u * j + 1u];
        float sl = 0.0f, sr = 0.0f;
        for (i = 0; i < ISO_BANDS; i++) {
            float g = iso.g[i], gt, bl, br;
            uint32_t k, ns;
            gt = iso_killed(i) || iso.v[i] <= -59.0f ? 0.0f : fm_db2lin(iso.v[i]);
            if (g == 0.0f && gt == 0.0f)
                continue;                        /* cut and quiet: nothing to do */
            bl = l;
            br = r;
            ns = ISO_NBASE[i] + iso.rnapp[i];
            for (k = 0; k < ns; k++) {
                const biquad_t *q = &b[i][k];
                bl = deck_biquad(q->b0, q->b1, q->b2, q->a1, q->a2, bl, &iso.s[i][k][0][0], &iso.s[i][k][0][1]);
                br = deck_biquad(q->b0, q->b1, q->b2, q->a1, q->a2, br, &iso.s[i][k][1][0], &iso.s[i][k][1][1]);
            }
            sl += bl * g;
            sr += br * g;
            {   /* the ramp: ~8 ms into the cut, ~20 ms out of it, one pole each way */
                float k2 = gt < g ? (1.0f / 50.0f) : (1.0f / 260.0f);
                g += (gt - g) * k2;
                if (fm_fabsf(g - gt) < 0.00001f)
                    g = gt;
                iso.g[i] = g;
            }
        }
        mix[2u * j] = sl;
        mix[2u * j + 1u] = sr;
    }
}

/* ---- the response curve (the screen's): the same chains, read as complex numbers ---- */

/* one biquad's response at cos w / sin w (and their doubles), as re + i*im */
static void iso_h(const biquad_t *b, float c1, float s1, float c2, float s2, float *re, float *im)
{
    float nr = b->b0 + b->b1 * c1 + b->b2 * c2, ni = -(b->b1 * s1 + b->b2 * s2);
    float dr = 1.0f + b->a1 * c1 + b->a2 * c2, di = -(b->a1 * s1 + b->a2 * s2), d = dr * dr + di * di;
    *re = (nr * dr + ni * di) / d;
    *im = (ni * dr - nr * di) / d;
}

static inline float iso_db(float m)              /* 20*log10(m): 20*log2(m)*log10(2) */
{
    return 20.0f * fm_log2f(m) * 0.30103f;
}

/* the response of the four bands at the p log-spaced frequencies fr[]: each band's dB in band[] (a cut band comes
 * out at its gain, zero: the caller draws its region hatched instead) and the complex sum of the four in tot[] —
 * the sum is of the complex responses, never of the dB, or the flat-at-neutral claim would draw a humped line
 * where DUBSTATION's computeKillResponse draws a flat one */
static void iso_curve(const float *fr, uint32_t p, float *band, uint32_t nband, float *tot, uint8_t *kill)
{
    uint32_t i, k;
    uint8_t kb = iso.kill;
    if (kill)
        *kill = kb;
    for (k = 0; k < p; k++) {
        float w = 6.2831853f * fr[k] / (float)AX_HZ;
        float c1 = fm_cosf(w), s1 = fm_sinf(w), c2 = c1 * c1 - s1 * s1, s2 = 2.0f * s1 * c1;
        float tr = 0.0f, ti = 0.0f;
        for (i = 0; i < ISO_BANDS; i++) {
            float re = 1.0f, im = 0.0f, g;
            uint32_t s, ns = ISO_NBASE[i] + iso.napp[i];
            g = kb >> i & 1u || iso.v[i] <= -59.0f ? 0.0f : fm_db2lin(iso.v[i]);
            for (s = 0; s < ns; s++) {
                float hr, hi, r = re, m = im;
                iso_h((const biquad_t *)&iso.cb[i][s], c1, s1, c2, s2, &hr, &hi);
                re = r * hr - m * hi;
                im = r * hi + m * hr;
            }
            re *= g;
            im *= g;
            if (i < nband)
                band[i * p + k] = iso_db(fm_sqrtf(re * re + im * im) + 1e-9f);
            tr += re;
            ti += im;
        }
        tot[k] = iso_db(fm_sqrtf(tr * tr + ti * ti) + 1e-9f);
    }
}
