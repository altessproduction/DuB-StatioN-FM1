/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: where the beats of a track are. A second read of the file, from its first frame and as fast as the main
 * loop allows, feeds an onset envelope: every 13 ms the rise of the energy in the bass (below 150 Hz) and in the
 * high band (the first difference: the hats and the snare). The first 24 seconds give the tempo (the
 * autocorrelation of the envelope, scored as a comb of four harmonics with a preference for tempos near 120 and a
 * bonus for the tempo an ID3 tag announces, then the period and the phase refined by summing the envelope on the
 * beat grid) and the first strong beat, the cue. A tracker then follows the beats to the end of the file, so the
 * grid is known where a transition ends even when the drummer is not a machine, and the last strong beat tells
 * where the track's beats end. The times are in frames of the file's own sample rate, numbered from its first
 * MPEG frame: the player counts the same frames. Main loop only. */

enum { AN_IDLE, AN_WIN, AN_RUN, AN_DONE, AN_FAIL };

#define AN_HOP44 576u                  /* the hop at 44.1 kHz: 13.07 ms */
#define AN_WIN1 1838u                  /* hops of the first window: 24 s */
#define AN_WIN2 3676u                  /* ... and of the second, when the first leaves the tempo unsure: 48 s */
#define AN_MINHOPS 256u                /* fewer (3.3 s) and there is no tempo */
#define AN_LAG0 18u                    /* the autocorrelation's first lag: 200 BPM is 23 hops at 44.1 kHz */
#define AN_LAGN 300u                   /* ... and 60 BPM's fourth harmonic is 306: lags 18 .. 317 */
#define AN_ER 64u                      /* the envelope past the window, a ring the tracker reads */
#define AN_ENV_SCALE 8192.0f           /* an envelope value as an integer: 0 .. 8 */
#define AN_MIN_STRONG 8u               /* fewer strong beats in a file and its grid is not trusted */
#define AN_BEATS_MAX 256u              /* as many beats of the window as are looked at */

typedef struct {
    uint8_t state;                     /* AN_* */
    uint8_t has_grid;                  /* 1: a tempo and a phase were found */
    uint8_t win;                       /* 1: the first window; 2: the second */
    uint8_t final;                     /* 1: no second window (the file is over, or too short for one) */
    uint8_t ac_done;                   /* 1: the window is complete, its autocorrelation is being computed */
    uint16_t bpm10;                    /* the track's tempo in tenths, in 70 .. 140 */
    uint16_t tag_bpm10;                /* what an ID3 tag says, 0 when nothing */
    uint16_t since_strong;             /* beats since the last strong one */
    uint16_t n_strong;                 /* strong beats so far */
    uint32_t fs;                       /* the file's sample rate */
    uint32_t hop_n;                    /* a hop, in samples of the file */
    uint32_t k;                        /* hops of envelope so far */
    uint32_t est_frames;               /* the length the file announces */
    uint32_t total_ft;                 /* its length once read to its end */
    uint32_t last_strong;              /* the last strong beat, file frames */
    uint32_t out_end;                  /* where the track's beats end (the last strong beat and two beats), file frames */
    uint32_t ac_at;                    /* the autocorrelation's cursor */
    float a_lp;                        /* the bass one-pole's coefficient */
    float bpm;                         /* beats a minute */
    float period;                      /* a beat of the first grid, file frames */
    float phase;                       /* the first beat of the first grid, file frames */
    float cue;                         /* the first strong beat, file frames */
    float g_t, g_p;                    /* the last beat found and the beat length there, file frames */
    float s_avg;                       /* the beat strengths' slow average */
    float P, bt, next_beat;            /* the tracker: the period, the last beat, the next one's prediction (hops) */
    float mean_env;
    float lp, px, le_prev, he_prev;    /* the envelope's filters */
    float ac[AN_LAGN];                 /* the autocorrelation */
    float acw[AN_LAGN];                /* ... with its slow hump removed */
    int16_t buf[2048];                 /* the frame being cut into hops (mixed to mono) */
    uint32_t fill;
    uint32_t fpos[64];                 /* the first byte of frame 256 i, i < 64: where a player may start from */
    uint16_t env[AN_WIN2];             /* the first window(s) */
    uint16_t er[AN_ER];
} analysis_t;

static void an_hop(analysis_t *a, float e);
static void an_ac_step(analysis_t *a, uint32_t n_lags);
static void an_track(analysis_t *a);
static void an_tempo_finish(analysis_t *a);

static void an_reset(analysis_t *a, uint32_t fs, uint32_t est_frames, uint16_t tag_bpm10)
{
    memset(a, 0, sizeof *a);
    a->state = AN_WIN;
    a->win = 1;
    a->fs = fs;
    a->est_frames = est_frames;
    a->tag_bpm10 = tag_bpm10;
    a->hop_n = (AN_HOP44 * fs + AX_HZ / 2u) / AX_HZ;
    a->a_lp = 1.0f - fm_expf(-FM_TWO_PI * 150.0f / (float)fs);
    a->P = 40.0f;
}

/* the envelope of hop p (a float: the integer storage is scaled) */
static float an_e(const analysis_t *a, int p)
{
    if (p < 0)
        p = 0;
    if ((uint32_t)p < (a->win == 2u ? AN_WIN2 : AN_WIN1))
        return (float)a->env[p] / AN_ENV_SCALE;
    return (float)a->er[(uint32_t)p & (AN_ER - 1u)] / AN_ENV_SCALE;
}

static float an_interp(const analysis_t *a, float p)          /* the envelope between two hops */
{
    int i = (int)fm_floorf(p);
    float f = p - (float)i;
    if (i < 0)
        return an_e(a, 0);
    return an_e(a, i) + (an_e(a, i + 1) - an_e(a, i)) * f;
}

/* the next frame of the file (1152 samples a channel) into the envelope */
static void an_feed(analysis_t *a, const mp3d_sample_t *pcm, uint32_t n, uint8_t stereo)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t l = pcm[i * 2u], r = stereo ? pcm[i * 2u + 1u] : l;
        a->buf[a->fill++] = (int16_t)((l + r) >> 1);
    }
    i = 0;
    while (a->fill - i >= a->hop_n) {
        uint32_t j, end = i + a->hop_n;
        float el = 0.0f, eh = 0.0f, le, he, fl, fh;
        for (j = i; j < end; j++) {
            float x = (float)a->buf[j] * (1.0f / 32768.0f);
            float d;
            a->lp += a->a_lp * (x - a->lp);
            el += a->lp * a->lp;
            d = x - a->px;
            eh += d * d;
            a->px = x;
        }
        le = fm_logf(el / (float)a->hop_n * 1024.0f + 1.0f);      /* the loudness of the bass, the hats */
        he = fm_logf(eh / (float)a->hop_n * 1024.0f * 0.25f + 1.0f);
        fl = le - a->le_prev;                             /* its rise is an onset */
        fh = he - a->he_prev;
        a->le_prev = le;
        a->he_prev = he;
        fl = fl > 0.0f ? fl : 0.0f;
        fh = fh > 0.0f ? fh : 0.0f;
        an_hop(a, fl + 0.5f * fh);
        i = end;
    }
    if (i) {
        ax_move(a->buf, a->buf + i, (a->fill - i) * sizeof(int16_t));
        a->fill -= i;
    }
    AX_STALL(60);                                /* the envelope of a frame: the simulator's model */
}

static void an_hop(analysis_t *a, float e)
{
    uint32_t v = (uint32_t)(e * AN_ENV_SCALE + 0.5f);
    if (v > 65535u)
        v = 65535u;
    if (a->k < AN_WIN2)
        a->env[a->k] = (uint16_t)v;
    a->er[a->k & (AN_ER - 1u)] = (uint16_t)v;
    a->k++;
    if (a->state == AN_WIN) {
        uint32_t need = a->win == 2u ? AN_WIN2 : AN_WIN1;
        if (a->k == need && !a->ac_done) {
            uint32_t i, sum = 0;
            for (i = 0; i < a->k; i++)
                sum += a->env[i];
            a->mean_env = (float)sum / (float)a->k;
            a->ac_at = 0;
            a->ac_done = 1;
        }
        if (a->ac_done)
            an_ac_step(a, 64);                           /* the autocorrelation, a slice at a time */
    } else if (a->state == AN_RUN) {
        an_track(a);
    }
}

/* ---- the tempo of the window ---- */

/* the autocorrelation of the window, mean removed, each lag over its own length, normalised by the variance */
static void an_ac_step(analysis_t *a, uint32_t n_lags)
{
    uint32_t N = a->k, done = 0;
    float m = a->mean_env;
    while (a->ac_at < AN_LAGN && done < n_lags) {
        uint32_t lag = AN_LAG0 + a->ac_at, k;
        float s = 0.0f;
        if (lag < N) {
            for (k = 0; k + lag < N; k++)
                s += ((float)a->env[k] - m) * ((float)a->env[k + lag] - m);
            s /= (float)(N - lag);
        }
        a->ac[a->ac_at] = s;
        a->ac_at++;
        done++;
    }
    if (a->ac_at == AN_LAGN)
        an_tempo_finish(a);
    else
        AX_STALL(500);                            /* the slice: 64 lags over the window */
}

/* the whitened autocorrelation at a fractional lag */
static float an_ac_at(const analysis_t *a, float lag)
{
    float x = lag - (float)AN_LAG0;
    int i = (int)x;
    float f;
    if (i <= 0)
        return a->acw[0];
    if (i >= (int)AN_LAGN - 1)
        return a->acw[AN_LAGN - 1u];
    f = x - (float)i;
    return a->acw[i] + (a->acw[i + 1] - a->acw[i]) * f;
}

/* what a grid is worth in the window: the mean strength of its beats, the means of its even and of its odd beats
 * (the beat is every other one when they differ), the first and the last strong beat (half the mean), how many
 * there are, and where the grid's last beat in the window is. Strengths and positions are in hops. */
static void an_grid_stats(const analysis_t *a, float P, float ph, uint32_t N, float *mean, float *even, float *odd,
                          float *first_strong, float *last_strong, uint32_t *n_strong, float *last_beat)
{
    float st[AN_BEATS_MAX];
    uint32_t j, nb = 0, ne = 0, no = 0;
    float sum = 0.0f, se = 0.0f, so = 0.0f;
    *first_strong = ph;
    *last_strong = ph;
    *last_beat = ph;
    *n_strong = 0;
    for (j = 0; j < AN_BEATS_MAX; j++) {
        float b = ph + P * (float)j;
        int c = (int)(b + 0.5f);
        float s;
        if ((uint32_t)c + 1u >= N)
            break;
        s = an_e(a, c - 1);
        if (an_e(a, c) > s)
            s = an_e(a, c);
        if (an_e(a, c + 1) > s)
            s = an_e(a, c + 1);
        st[j] = s;
        sum += s;
        nb++;
        if (j & 1u) {
            so += s;
            no++;
        } else {
            se += s;
            ne++;
        }
    }
    *mean = nb ? sum / (float)nb : 0.0f;
    *even = ne ? se / (float)ne : 0.0f;
    *odd = no ? so / (float)no : 0.0f;
    for (j = 0; j < nb; j++) {
        if (st[j] >= 0.5f * *mean) {
            if (!*n_strong)
                *first_strong = ph + P * (float)j;
            *last_strong = ph + P * (float)j;
            (*n_strong)++;
        }
        *last_beat = ph + P * (float)j;
    }
}

static void an_tempo_finish(analysis_t *a)
{
    static const float W[4] = { 1.0f, 0.6f, 0.4f, 0.25f };
    uint32_t N = a->k, i, n_strong = 0;
    int ti, h;
    float var = 0.0f, hop_rate, best_s = -1.0f, sum_s = 0.0f, tbpm = 0.0f, best_t = 120.0f;
    float p0, p, ph, best_p = 40.0f, best_ph = 0.0f, best_sum = -1.0f;
    float mean = 0.0f, even = 0.0f, odd = 0.0f, first_strong, last_strong, last_beat, bpm, d;
    AX_STALL(12000);                             /* the tempo, the period and the phase: the window's one long job */
    a->ac_done = 0;
    for (i = 0; i < N; i++) {
        float x = (float)a->env[i] - a->mean_env;
        var += x * x;
    }
    var /= (float)N;
    if (var <= 0.0f) {                                   /* silence */
        a->state = AN_FAIL;
        return;
    }
    for (i = 0; i < AN_LAGN; i++)
        a->ac[i] /= var;
    for (i = 0; i < AN_LAGN; i++) {                      /* the slow hump off: what is left is the peaks */
        uint32_t j, lo = i > 8u ? i - 8u : 0, hi = i + 8u < AN_LAGN ? i + 8u : AN_LAGN - 1u;
        float s = 0.0f;
        for (j = lo; j <= hi; j++)
            s += a->ac[j];
        a->acw[i] = a->ac[i] - s / (float)(hi - lo + 1u);
    }
    hop_rate = (float)a->fs / (float)a->hop_n;
    if (a->tag_bpm10)
        tbpm = (float)a->tag_bpm10 * 0.1f;
    for (ti = 0; ti <= 280; ti++) {                      /* 60 .. 200 BPM, half a beat at a time */
        float t = 60.0f + 0.5f * (float)ti;
        float lag = 60.0f * hop_rate / t, s = 0.0f, x;
        for (h = 0; h < 4; h++)
            s += W[h] * an_ac_at(a, lag * (float)(h + 1));
        if (s < 0.0f)
            s = 0.0f;
        x = fm_log2f(t / 120.0f) / 0.9f;                 /* tempos near 120 are the common ones */
        s *= fm_expf(-0.5f * x * x);
        if (tbpm > 0.0f) {
            float r = fm_log2f(t / tbpm);                /* the tag's tempo, or its octave */
            r -= fm_floorf(r + 0.5f);
            s *= 1.0f + 0.6f * fm_expf(-0.5f * r * r / 0.0009f);
        }
        sum_s += s;
        if (s > best_s) {
            best_s = s;
            best_t = t;
        }
    }
    if (!a->final && a->win == 1u && best_s < 2.5f * (sum_s / 281.0f) &&
        a->est_frames > AN_WIN2 * a->hop_n + 9216u) {
        a->win = 2;                                      /* unsure: the second window, when the file is long enough */
        return;
    }
    /* the period and the phase, finely: the envelope summed on the grid (a tempo off by a tenth of a percent
     * walks 25 ms off the beats in 24 s) */
    p0 = 60.0f * hop_rate / best_t;
    for (ti = 0; ti <= 40; ti++) {
        p = p0 * (1.0f + 0.002f * (float)(ti - 20));
        for (ph = 0.0f; ph < p; ph += 0.25f) {
            uint32_t nb = 0;
            float s = 0.0f, b;
            for (b = ph; b + 1.0f < (float)N; b += p) {
                s += an_interp(a, b);
                nb++;
            }
            if (nb < 4u)
                break;
            s /= (float)nb;
            if (s > best_sum) {
                best_sum = s;
                best_p = p;
                best_ph = ph;
            }
        }
    }
    if (best_sum <= 0.0f) {
        a->state = AN_FAIL;
        return;
    }
    ph = best_ph;
    for (d = -0.25f; d <= 0.2501f; d += 0.05f) {         /* the phase, a twentieth of a hop at a time */
        uint32_t nb = 0;
        float s = 0.0f, b;
        for (b = ph + d; b + 1.0f < (float)N; b += best_p) {
            s += an_interp(a, b);
            nb++;
        }
        if (nb && s / (float)nb > best_sum) {
            best_sum = s / (float)nb;
            best_ph = ph + d;
        }
    }
    p = best_p;
    ph = best_ph;
    an_grid_stats(a, p, ph, N, &mean, &even, &odd, &first_strong, &last_strong, &n_strong, &last_beat);
    if (mean > 0.0f && (even < 0.55f * odd || odd < 0.55f * even)) {     /* one beat in two carries it */
        if (even >= odd)
            p *= 2.0f;
        else
            ph += p, p *= 2.0f;
    }
    bpm = 60.0f * hop_rate / p;
    while (bpm < 69.5f) {                                /* counted in 70 .. 140 */
        bpm *= 2.0f;
        p *= 0.5f;
    }
    while (bpm >= 139.5f) {
        bpm *= 0.5f;
        p *= 2.0f;
    }
    an_grid_stats(a, p, ph, N, &mean, &even, &odd, &first_strong, &last_strong, &n_strong, &last_beat);
    a->bpm = bpm;
    a->bpm10 = (uint16_t)(bpm * 10.0f + 0.5f);
    a->period = p * (float)a->hop_n;
    a->phase = ph * (float)a->hop_n;
    a->cue = first_strong * (float)a->hop_n;
    a->g_p = a->period;
    a->g_t = last_beat * (float)a->hop_n;
    a->last_strong = (uint32_t)(last_strong * (float)a->hop_n);
    a->n_strong = (uint16_t)n_strong;
    a->s_avg = mean > 0.0f ? mean : 0.001f;
    a->P = p;
    a->bt = last_beat;
    a->next_beat = last_beat + p;
    a->has_grid = 1;
    a->state = AN_RUN;
}

/* ---- the beats after the window: the tracker ---- */

static void an_track(analysis_t *a)
{
    uint32_t guard = 0;
    while (a->next_beat + 6.0f <= (float)a->k && guard++ < 16u) {
        int c = (int)(a->next_beat + 0.5f), wi = (int)(a->P * 0.125f), q, best = c;
        float bv = -1.0f, y0, y1, y2, den, d = 0.0f, delta, s;
        if (wi < 1)
            wi = 1;
        if (wi > 5)
            wi = 5;
        for (q = c - wi; q <= c + wi; q++) {             /* the beat is the strongest hop around the prediction */
            float v = an_e(a, q);
            if (v > bv) {
                bv = v;
                best = q;
            }
        }
        y0 = an_e(a, best - 1);
        y1 = bv;
        y2 = an_e(a, best + 1);
        den = y0 - 2.0f * y1 + y2;
        if (den < -1e-9f) {                              /* between the hops, where the peak really is */
            d = 0.5f * (y0 - y2) / den;
            d = ax_clampf(d, -0.5f, 0.5f);
        }
        delta = (float)best + d - a->bt;
        if (delta > 0.8f * a->P && delta < 1.2f * a->P)
            a->P += 0.1f * (delta - a->P);              /* the tempo drifts: follow it, slowly */
        a->bt = (float)best + d;
        a->next_beat = a->bt + a->P;
        s = y1;
        if (s >= 0.5f * a->s_avg) {
            a->last_strong = (uint32_t)(a->bt * (float)a->hop_n);
            a->since_strong = 0;
            a->n_strong++;
        } else {
            a->since_strong++;
        }
        a->s_avg += 0.1f * (s - a->s_avg);
        a->g_t = a->bt * (float)a->hop_n;
        a->g_p = a->P * (float)a->hop_n;
    }
}

/* the file is over: the grid is final (a short file gets its tempo from what there is of it) */
static void an_end(analysis_t *a, uint32_t total_ft)
{
    a->total_ft = total_ft;
    a->final = 1;
    if (a->state == AN_WIN) {
        if (a->k >= AN_MINHOPS) {
            uint32_t i, sum = 0;
            for (i = 0; i < a->k; i++)
                sum += a->env[i];
            a->mean_env = (float)sum / (float)a->k;
            a->ac_at = 0;
            an_ac_step(a, AN_LAGN);
        }
        if (a->state == AN_WIN)
            a->state = AN_FAIL;
    }
    if (a->state == AN_RUN)
        a->state = AN_DONE;
    a->has_grid = a->state == AN_DONE && a->n_strong >= AN_MIN_STRONG && a->last_strong != 0;
    a->out_end = 0;
    if (a->has_grid) {
        uint32_t e = a->last_strong + (uint32_t)(2.0f * a->g_p);
        a->out_end = e < total_ft ? e : total_ft;
    }
}

/* the first beat of the grid at or after a file frame */
static float an_beat_after(const analysis_t *a, float ft)
{
    float n = (ft - a->g_t) / a->g_p;
    float m = fm_floorf(n);
    if (n > m)
        m += 1.0f;
    if (m < 0.0f)
        m = 0.0f;
    return a->g_t + m * a->g_p;
}
