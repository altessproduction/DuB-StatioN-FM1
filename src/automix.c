/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the playlist and its transitions. A playlist is a folder's MP3s, or the tracks an M3U file names
 * (browser.c). When it opens, its first track starts on one deck and its second is loaded on the other, where a
 * second read of its file counts its beats (analysis.c). Once the playing track's beats are known to the end of its
 * file, the transition is placed: it ends on one of that track's beats near where its own beats end, the next track
 * starts half a transition sooner so that its first strong beat falls in the middle of it, and it plays at the speed
 * that puts its beats on the same grid (an octave away when the tempos are far: half or double time). The faders
 * cross meanwhile (equal power, or linear), and the bass may change hands in the first half. When a track's beats
 * could not be found, the next track starts where the file ends, sample for sample: no gap. With the automix off
 * there is no playlist work at all: the two decks are the user's, loaded by hand (SAVE deck A, Shift+SAVE deck B
 * in the list) and driven by the transport keys, each alone or both together at their own faders; nothing starts
 * by itself, and nothing is re-timed.
 *
 * Time is counted in output frames by the render (ax_of), and stops while the playlist is paused, so every moment
 * of a transition is the same for the render and the main loop. Main loop only. */

enum { AM_NONE, AM_START, AM_OUT, AM_IN };   /* a deck's part: none, the first track waiting for its tempo, the
                                              * one playing, the one loaded for the transition */
#define AM_BUDGET 24u                        /* MPEG frames a pass of the main loop decodes, players and analyses */
#define AM_START_MS 4000u                    /* how long the first track waits for its tempo before it plays all the same */

static volatile uint32_t ax_of;              /* output frames since the start: the render advances it, the main loop reads */
static volatile uint8_t am_hold;             /* 1: the playlist is paused */
static uint8_t am_role[2], am_synced[2];     /* ... and whether its beats are on the master's grid */
static uint8_t am_open, am_over, am_planned, am_gridded, am_mixreq, am_master_set;
static float am_master;                      /* the playlist's tempo */
static float am_trim[2], am_base[2];         /* each deck's nudge, and the speed it was started at */
static uint32_t am_load_ms[2], am_t0, am_t1, am_count;
static int16_t am_cur;                       /* the track playing */
static uint8_t am_hand[2];                   /* 1: the deck's track was queued by hand (SAVE in the list): the
                                              * automix takes it at the next transition instead of the order's */

static uint32_t am_now(void) { return ax_of; }

#ifdef PLAT_HOST
#include <stdio.h>
static uint32_t am_tr;
#define AM_TR() do { \
        if (++am_tr >= 2000u) { \
            am_tr = 0; \
            printf("am@%u roles %u%u states %u%u an %u%u grid %u%u done %u%u planned %u master %u of %u afr %u/%u off %u/%u bpm %u/%u\n", \
                   (unsigned)plat_ms(), (unsigned)am_role[0], (unsigned)am_role[1], \
                   (unsigned)dk[0].state, (unsigned)dk[1].state, \
                   (unsigned)dk[0].an.state, (unsigned)dk[1].an.state, \
                   (unsigned)dk[0].an.has_grid, (unsigned)dk[1].an.has_grid, \
                   (unsigned)dk[0].done, (unsigned)dk[1].done, \
                   (unsigned)am_planned, (unsigned)am_master_set, (unsigned)ax_of, \
                   (unsigned)dk[0].aframe, (unsigned)dk[1].aframe, \
                   (unsigned)dk[0].asrc.off, (unsigned)dk[1].asrc.off, \
                   (unsigned)dk[0].an.bpm10, (unsigned)dk[1].an.bpm10); \
        } \
    } while (0)
#else
#define AM_TR() do { } while (0)
#endif

static void am_set_master(float bpm)
{
    am_master = bpm;
    am_master_set = 1;
}

/* the deck the room hears: the one fading in while a transition runs (the mix lands on it), else the
 * one whose part is the playing out, else any deck playing at all */
static int am_lead(void)
{
    int i;
    for (i = 0; i < 2; i++)
        if (am_role[i] == AM_IN && dk[i].state == DK_PLAYING)
            return i;
    for (i = 0; i < 2; i++)
        if (am_role[i] == AM_OUT && dk[i].state == DK_PLAYING)
            return i;
    for (i = 0; i < 2; i++)
        if (dk[i].state == DK_PLAYING)
            return i;
    return -1;
}

/* the tempo the room hears, in tenths of a beat a minute, 0 when nothing plays and nothing is known:
 * the lead deck's own beats at the rate it plays them (the automix's re-timing included: a deck held
 * on the master's grid reads the master here), the master while the lead deck's grid is still on its
 * way. The big BPM over the decks and the echo's sync read this */
static int32_t am_play_bpm10(void)
{
    int ld = am_lead();
    float b;
    if (ld < 0)
        return 0;
    b = dk[ld].an.bpm * dk[ld].rate;
    if (b > 30.0f && b < 300.0f)
        return (int32_t)(b * 10.0f + 0.5f);
    if (am_master_set)
        return (int32_t)(am_master * 10.0f + 0.5f);
    return 0;
}

/* the track after t, -1 once the playlist is over (it starts again when the setting says so) */
static int am_next_track(int t)
{
    if (t + 1 < (int)pl_n)
        return t + 1;
    return set.repeat ? 0 : -1;
}

/* the speed that brings a track of this tempo onto the master's: an octave away when they are far (half or double
 * time), 1 when even that is more than the setting allows */
static float am_ratio(float bpm)
{
    float r, lim;
    uint8_t k = set.max_tempo < N_MAX_TEMPO ? set.max_tempo : 0;
    if (!am_master_set || bpm <= 0.0f)
        return 1.0f;
    r = am_master / bpm;
    while (r > 1.4142136f)
        r *= 0.5f;
    while (r < 0.70710678f)
        r *= 2.0f;
    lim = 1.0f + (float)MAX_TEMPO[k] * 0.01f;
    if (r > lim || r < 1.0f / lim)
        return 1.0f;
    return r;
}

/* 1: a track of this tempo, at that speed, has its beats where the master's are */
static int am_on_grid(float bpm, float ratio)
{
    float m;
    if (!am_master_set || bpm <= 0.0f)
        return 0;
    m = bpm * ratio / am_master;
    while (m < 0.75f)
        m *= 2.0f;
    while (m > 1.5f)
        m *= 0.5f;
    return fm_fabsf(m - 1.0f) < 0.02f;
}

static uint32_t am_beat_len(void)             /* a master beat, in output frames */
{
    return (uint32_t)(60.0f * (float)AX_HZ / (am_master_set ? am_master : 120.0f) + 0.5f);
}

static uint32_t am_len(void)                  /* a transition */
{
    uint8_t k = set.mix_len < N_MIX ? set.mix_len : 0;
    return (uint32_t)MIX_BEATS[k] * am_beat_len();
}

/* the output frame at which the deck reaches a frame of its file */
static uint32_t am_file_time(const deck_t *d, float ft)
{
    return d->t0 + (uint32_t)((ft - d->ft_start) / d->rate);
}

/* a track on a deck: the ones that are not audio the decks play are stepped over. The track loaded, -1 none */
static int am_load(int di, int t)
{
    int tries = 0;
    while (t >= 0 && tries++ <= (int)pl_n) {
        if (deck_load(&dk[di], di, (uint16_t)t, pl[t].cluster, pl[t].size) == 0) {
            am_load_ms[di] = plat_ms();
            return t;
        }
        t = am_next_track(t);
    }
    return -1;
}

/* the user queues a file of the browser (SAVE in the list) as a deck's next track: the deck plays it at the next
 * transition, whatever the order said, and the order resumes from it when it is one of the playlist's. 0 queued,
 * -1 the deck is taken (armed for its transition, or playing), -2 the file does not play */
static int am_enqueue(int di, uint32_t cluster, uint32_t size)
{
    int i, t = -1;
    if (!am_open || dk[di].state == DK_ARMED || dk[di].state == DK_PLAYING) {
#ifdef PLAT_HOST
        printf("am_enqueue deck %d refused (open %u state %u)\n", di, (unsigned)am_open, (unsigned)dk[di].state);
#endif
        return -1;
    }
    for (i = 0; i < (int)pl_n; i++)
        if (pl[i].cluster == cluster && pl[i].size == size) {
            t = i;
            break;
        }
    if (deck_load(&dk[di], di, t < 0 ? 0xFFFFu : (uint16_t)t, cluster, size) < 0)
        return -2;
    am_hand[di] = 1;
    if (t >= 0)
        am_cur = (int16_t)t;                     /* the order follows from the queued track */
#ifdef PLAT_HOST
    printf("am_enqueue deck %d track %d\n", di, t);
#endif
    return 0;
}

/* a deck plays its file from its first frame */
static void am_begin(int di)
{
    deck_t *d = &dk[di];
    float ratio = am_ratio(d->an.bpm);
    am_base[di] = ratio;
    am_trim[di] = 1.0f;
    am_synced[di] = am_on_grid(d->an.bpm, ratio);
    deck_arm(d, di, am_now() + 512u, 0.0f, ratio, set.keylock);
    d->synced = am_synced[di];
}

static void am_stop(void)
{
    deck_halt(&dk[0]);
    deck_halt(&dk[1]);
    am_role[0] = am_role[1] = AM_NONE;
    am_open = am_over = am_planned = am_mixreq = 0;
    am_hand[0] = am_hand[1] = 0;
    am_cur = -1;
}

/* the playlist that is loaded (browser.c) starts */
static void am_start(void)
{
    int t;
    deck_reset(&dk[0]);
    deck_reset(&dk[1]);
    am_role[0] = am_role[1] = AM_NONE;
    am_open = am_over = am_planned = am_mixreq = am_gridded = 0;
    am_hand[0] = am_hand[1] = 0;
    am_count = 0;
    am_cur = -1;
    am_hold = 0;
    am_master_set = 0;
    if (!set.tempo_auto && set.bpm10 >= 300 && set.bpm10 <= 3000)
        am_set_master((float)set.bpm10 * 0.1f);
    t = am_load(0, 0);
    if (t < 0) {
        app_say("PLAYLIST", "AUCUN TITRE LISIBLE");
        return;
    }
    am_role[0] = AM_START;
    if (pl_n > 1u && am_load(1, am_next_track(t)) >= 0)
        am_role[1] = AM_IN;
    am_open = 1;
}

/* ---- the transitions ---- */

static void am_retime(int di, float ratio);    /* defined with the nudges, below */

/* the incoming takes over from the outgoing between t_start and t_end. len: the length meant (the one there is when
 * the end is too near). gridded: both have beats, the transition ends on one of the outgoing's. Main loop. */
static void am_transition(int oi, int ii, uint32_t t_end, uint32_t len, int gridded)
{
    deck_t *o = &dk[oi], *in = &dk[ii];
    uint32_t now = am_now(), t_start, d, half, f, total;
    float ratio, rate, sf;
    int law = set.fade_law == 0, swap = set.bass_swap, mix = set.automix, hand;
    if ((int32_t)(t_end - now) < 512)
        t_end = now + 512u;
    ratio = mix && in->an.has_grid ? am_ratio(in->an.bpm) : 1.0f;
    t_start = t_end;
    if (mix) {
        t_start = t_end - len;
        if ((int32_t)(t_start - now) < 512)
            t_start = now + 512u;
    }
    d = t_end - t_start;
    half = d / 2u;
    rate = ratio * (float)in->an.fs / (float)AX_HZ;   /* file frames an output frame */
    sf = 0.0f;
    total = in->an.total_ft ? in->an.total_ft : in->info.est_frames;
    if (mix && in->an.has_grid && d) {           /* its first strong beat in the middle of the transition */
        sf = in->an.cue - 0.5f * (float)d * rate;
        while (sf < 0.0f)
            sf += in->an.g_p;
        if (total && sf + 3.0f * (float)MP3_SAMPLES > (float)total)
            sf = 0.0f;
    }
    swap = swap && d;
    hand = in->state == DK_PLAYING && in->t0 != NEVER && !in->paused && !in->rew;
    if (!hand)
        deck_arm(in, ii, t_start, sf, ratio, set.keylock);
    am_base[ii] = ratio;
    am_trim[ii] = 1.0f;
    am_synced[ii] = am_on_grid(in->an.bpm, ratio);
    in->synced = am_synced[ii];
    if (hand)
        am_retime(ii, ratio);                      /* its speed becomes the plan's, where it is */
    f = plat_lock();
    in->fade_pow = (uint8_t)law;
    o->fade_pow = (uint8_t)law;
    if (mix) {
        if (hand) {                                /* started ahead of the plan by hand (a black key): it goes on
                                                    * from where it is, already in — no fade of its own */
            in->fh_a = 0;
            in->fh_b = 1;
            in->fh_0 = 1.0f;
            in->fh_1 = 1.0f;
            in->fl_a = 0;
            in->fl_b = 1;
            in->fl_0 = 1.0f;
            in->fl_1 = 1.0f;
            in->swap = in->hp_on = 0u;
        } else {
            in->fh_a = 0;
            in->fh_b = d;
            in->fh_0 = 0.0f;
            in->fh_1 = 1.0f;
            in->fl_a = 0;
            in->fl_b = half;
            in->fl_0 = 0.0f;
            in->fl_1 = 1.0f;
            in->swap = in->hp_on = (uint8_t)swap;
        }
        o->fh_a = t_start - o->t0;
        o->fh_b = t_end - o->t0;
        o->fh_0 = 1.0f;
        o->fh_1 = 0.0f;
        o->fl_a = o->fh_a;
        o->fl_b = swap ? o->fh_a + half : o->fh_b;
        o->fl_0 = 1.0f;
        o->fl_1 = 0.0f;
        o->swap = o->hp_on = (uint8_t)swap;
    }
    plat_unlock(f);
    if (!am_planned)
        am_count++;                              /* a transition placed again (a nudge, a command) is the same one */
    am_planned = 1;
    am_gridded = (uint8_t)gridded;
    am_hand[ii] = 0;                             /* its track is committed: the order follows from it */
    am_t0 = t_start;
    am_t1 = t_end;
}

/* where the transition from the outgoing to the incoming ends, and it. now_end: it is asked for (a command): it ends
 * a transition's length from now, on a beat. len: 0 when the next track follows with no fade */
static void am_place(int oi, int ii, uint32_t len, int now_end)
{
    deck_t *o = &dk[oi], *in = &dk[ii];
    uint32_t now = am_now(), g = am_beat_len(), total, t_end, lim;
    float e;
    int gridded = set.automix && o->an.has_grid && in->an.has_grid && am_synced[oi];
#ifdef PLAT_HOST
    printf("am_place o %d in %d len %u now_end %d gridded %d oan %u ian %u sync %u\n",
           oi, ii, (unsigned)len, now_end, gridded,
           (unsigned)o->an.state, (unsigned)in->an.state, (unsigned)am_synced[oi]);
#endif
    total = o->an.total_ft ? o->an.total_ft : o->info.est_frames;
    lim = o->an.state == AN_DONE ? o->an.out_end : total;   /* its beats are known to the end: no further */
    if (now_end) {
        if (gridded) {
            float ft = o->ft_start + o->rate * (float)(int32_t)(now + len - o->t0);
            t_end = am_file_time(o, an_beat_after(&o->an, ft));
        } else {
            t_end = now + len;
        }
    } else if (gridded) {
        e = an_beat_after(&o->an, (float)o->an.out_end - 0.5f * o->an.g_p);   /* the beat where its beats end */
        if (e + (float)MP3_SAMPLES > (float)lim)
            e -= o->an.g_p;
        if (e < o->an.cue)
            e = o->an.cue;
        t_end = am_file_time(o, e);
        while ((int32_t)(t_end - now) < (int32_t)(len + g) && e + o->an.g_p + (float)MP3_SAMPLES <= (float)lim) {
            e += o->an.g_p;                             /* its beats are not known this far yet (the scan is behind):
                                                         * the grid goes on, while the file has it */
            t_end = am_file_time(o, e);
        }
    } else {
        t_end = am_file_time(o, (float)total);          /* the end of the file, sample for sample */
    }
    am_transition(oi, ii, t_end, len, gridded);
}

/* the outgoing's file ended inside the transition, before its fade was to end there: the incoming's fade, meant to end
 * with the outgoing's, ends at once instead (a tenth of a second), from where it is */
static void am_fade_home(deck_t *in)
{
    uint32_t f = plat_lock();
    int32_t t = (int32_t)(am_now() - in->t0);
    if (in->t0 != NEVER && t >= 0 && in->fh_b && (int32_t)in->fh_b > t) {
        in->fh_0 = deck_fade(t, in->fh_a, in->fh_b, in->fh_0, in->fh_1, in->fade_pow);
        in->fh_a = 0;
        in->fh_b = (uint32_t)t + AX_HZ / 10u;
        in->fl_0 = deck_fade(t, in->fl_a, in->fl_b, in->fl_0, in->fl_1, in->fade_pow);
        in->fl_a = 0;
        in->fl_b = (uint32_t)t + AX_HZ / 20u;
    }
    plat_unlock(f);
}

/* the transition is over: the deck that faded out takes the track after the one playing */
static void am_advance(int o)
{
    int in = 1 - o, t;
#ifdef PLAT_HOST
    printf("am_advance o %d track %u next\n", o, (unsigned)dk[in].track);
#endif
    am_fade_home(&dk[in]);
    if (!(am_hand[o] && dk[o].state != DK_EMPTY))
        deck_reset(&dk[o]);                      /* a track queued by hand on the freed deck survives the reset */
    am_role[o] = AM_NONE;
    am_role[in] = AM_OUT;
    if (dk[in].track != 0xFFFFu)
        am_cur = (int16_t)dk[in].track;          /* a track queued from outside the playlist leaves the order where
                                                  * it was */
    am_planned = 0;
    if (am_hand[o] && dk[o].state != DK_EMPTY) {
        am_role[o] = AM_IN;                      /* the user's pick waits on the freed deck: it is the next one */
    } else {
        t = am_next_track(dk[in].track != 0xFFFFu ? dk[in].track : am_cur);
        if (t >= 0 && am_load(o, t) >= 0)
            am_role[o] = AM_IN;
    }
}

static int am_out(void)                       /* the deck playing, -1 none */
{
    int i;
    for (i = 0; i < 2; i++)
        if (am_role[i] == AM_OUT && dk[i].state == DK_PLAYING)
            return i;
    return -1;
}

/* a deck's speed changes from now on, where it is (a nudge): no jump in what it plays */
static void am_shift_fade(deck_t *d, volatile uint32_t *a, volatile uint32_t *b, volatile float *g0,
                          volatile float *g1, int32_t t)
{
    if (!*b)
        return;                                           /* no fade */
    if ((int32_t)*b <= t) {                               /* over: its end gain stays */
        *a = 0;
        *b = 1;
        return;
    }
    if ((int32_t)*a >= t) {                               /* still ahead: it moves with the deck */
        *a -= (uint32_t)t;
        *b -= (uint32_t)t;
        return;
    }
    *g0 = deck_fade(t, *a, *b, *g0, *g1, d->fade_pow);   /* in progress: it goes on from where it is */
    *a = 0;
    *b -= (uint32_t)t;
}

static void am_retime(int di, float ratio)
{
    deck_t *d = &dk[di];
    uint32_t f = plat_lock(), now = am_now();
    int32_t t = (int32_t)(now - d->t0);
    if (d->state == DK_PLAYING && t > 0) {
        d->ft_start = d->ft_start + d->rate * (float)t;
        d->rate = ratio * (float)d->an.fs / (float)AX_HZ;
        d->t0 = now;
        am_shift_fade(d, &d->fh_a, &d->fh_b, &d->fh_0, &d->fh_1, t);
        am_shift_fade(d, &d->fl_a, &d->fl_b, &d->fl_0, &d->fl_1, t);
        if (d->stretch) {                                 /* the segments placed for the old time are dropped: the
                                                         * render joins at the nominal places until new ones come */
            d->ws_pub = 0;
            d->ws_isr = 0;
        }
    } else if (d->state == DK_ARMED) {
        d->rate = ratio * (float)d->an.fs / (float)AX_HZ;
    }
    plat_unlock(f);
}

/* the deck's nudge, in thousandths (a turn of PRESETS or ALGORITHM: two a detent, 80 at most either way) */
static void am_nudge(int di, int steps)
{
    float v = am_trim[di] * 1000.0f + (float)(2 * steps);
    int o;
    v = ax_clampf(v, 920.0f, 1080.0f);
    am_trim[di] = v * 0.001f;
    am_retime(di, am_base[di] * am_trim[di]);
    o = am_out();
    if (o == di && am_planned && (int32_t)(am_now() - am_t0) < 0 && am_role[1 - di] == AM_IN)
        am_place(di, 1 - di, set.automix ? am_len() : 0u, 0);   /* its beats moved: the transition follows them */
}

/* ---- the main loop ---- */

/* the deck goes back to a file frame at once — the pull-up's end sends it to its top, a cue key to its point —
 * armed anew there, held there when held is set (a cue: Op1 or Op6 lets it go). Its fade windows went with the
 * timeline they were placed on: full now, until the next transition places them again */
static void am_rearm(int di, float ft, int held)
{
    deck_t *d = &dk[di];
    float ratio = d->rate > 0.0f ? d->rate * (float)AX_HZ / (float)d->an.fs : 1.0f;   /* the file's speed if it never played */
    uint32_t f;
    deck_arm(d, di, am_now() + 512u, ft, ratio, d->stretch);
    f = plat_lock();
    d->fh_a = 0;
    d->fh_b = 1;
    d->fh_0 = 1.0f;
    d->fh_1 = 1.0f;
    d->fl_a = 0;
    d->fl_b = 1;
    d->fl_0 = 1.0f;
    d->fl_1 = 1.0f;
    d->swap = d->hp_on = 0u;
    d->rew = 0u;
    d->rwr = 0;
    d->r_pos = 0.0f;
    d->paused = held ? 1u : 0u;
    plat_unlock(f);
}

/* the decoders: the pull-up's producers first (the render waits on their streams), then the players, then the
 * analyses, a pass's budget of frames between them; the pull-ups that ran their seconds hand their decks back
 * to their tops; the decks that were armed start, and the time stretch's segments are placed */
static void am_feed(void)
{
    uint32_t k;
    int i, start = 0;
    for (k = 0; k < AM_BUDGET; k++) {
        int did = 0;
        for (i = 0; i < 2 && !did; i++)
            did = deck_rew_step(&dk[(uint32_t)(i + start) & 1u], (i + start) & 1);
        for (i = 0; i < 2 && !did; i++)
            did = deck_play_step(&dk[(uint32_t)(i + start) & 1u], (i + start) & 1);
        for (i = 0; i < 2 && !did; i++)
            did = deck_scan_step(&dk[(uint32_t)(i + start) & 1u]);
        if (!did)
            break;
        start ^= 1;
        AX_STALL(AM_MP3_US);
    }
    for (i = 0; i < 2; i++) {
        deck_t *d = &dk[i];
        if (d->rew == 1u && (uint32_t)(am_now() - d->rew_t0) >= REW_FRAMES)
            d->rew = 2u;                                 /* the pull-up ran its seconds */
        if (d->rew == 2u)
            am_rearm(i, 0.0f, 0);                        /* the pull-up over: back at its top, it plays on */
        deck_prime(&dk[i], am_now());
        deck_wsola(&dk[i], i);
    }
}

static void am_step(void)
{
    int i, o, in;
    uint32_t now, total, t_end, len;
    if (!am_open)
        return;
    AM_TR();
    if (stk_event == STK_EV_GONE || stk_event == STK_EV_BAD) {
        am_stop();                                        /* the stick is gone: nothing can be read any more */
        return;
    }
    for (i = 0; i < 2; i++) {                             /* a loaded deck waits for its tempo, a moment at most */
        deck_t *d = &dk[i];
        if (d->state != DK_LOADING)
            continue;
        if (!(d->an.state != AN_WIN || d->aerr || plat_ms() - am_load_ms[i] > AM_START_MS))
            continue;
        if (!am_master_set && d->an.has_grid && set.tempo_auto)
            am_set_master(d->an.bpm);                     /* the first track with beats sets the tempo */
        if (am_role[i] == AM_START) {
            am_begin(i);
            am_role[i] = AM_OUT;
            am_cur = (int16_t)d->track;
        } else if (am_role[i] == AM_IN) {
            d->state = DK_READY;
        }
    }
    if (!set.automix) {                      /* the automix is off: the decks are the user's — the transport keys
                                              * drive them, nothing is placed, nothing is loaded, no deck is
                                              * re-timed; a playlist left open just ends with its last track */
        o = am_out();
        if (o >= 0 && dk[o].done && !am_planned)
            am_over = 1;                     /* the last track is over */
        return;
    }
    for (i = 0; i < 2; i++) {                /* a track whose tempo came after it began takes its place on the
                                              * master's grid now (nothing is placed on its beats yet) */
        deck_t *d = &dk[i];
        float ratio;
        if (am_role[i] != AM_OUT || !d->an.has_grid || am_synced[i] || am_planned || d->state != DK_PLAYING)
            continue;
        if (!am_master_set && set.tempo_auto)
            am_set_master(d->an.bpm);
        ratio = am_ratio(d->an.bpm);
        if (!am_on_grid(d->an.bpm, ratio))
            continue;
        am_retime(i, ratio);
        am_base[i] = ratio;
        am_trim[i] = 1.0f;
        am_synced[i] = 1;
        d->synced = 1;
    }
    o = am_out();
    if (o < 0)
        return;
    in = 1 - o;
    now = am_now();
    len = set.automix ? am_len() : 0u;
    if (am_role[in] != AM_IN) {                       /* nothing loaded for a next transition */
        if (dk[o].done && !am_planned)
            am_over = 1;                              /* the last track is over */
        return;
    }
    if (dk[in].state == DK_ARMED || dk[in].state == DK_PLAYING) {
        if (dk[o].done && am_planned)
            am_advance(o);                            /* the outgoing's file is over: hand the playlist over */
        return;                                       /* the mix is under way: its planning is done */
    }
    if (dk[in].state != DK_READY)
        return;                                       /* the next track is still being read */
    if (am_mixreq) {                                  /* asked: the transition starts now */
        am_mixreq = 0;
        if (!am_planned || (int32_t)(now - am_t0) < 0)
            am_place(o, in, len, 1);
    }
    if (dk[o].done) {
        if (am_planned && (int32_t)(now - am_t0) < 0)
            am_place(o, in, len / 2u, 1);                 /* its file ended before its fade was to start */
        else if (am_planned)
            am_advance(o);
        else
            am_place(o, in, 0u, 0);                       /* it ended while the next track was still being read */
        return;
    }
    if (am_planned)
        return;
    total = dk[o].an.total_ft ? dk[o].an.total_ft : dk[o].info.est_frames;
    t_end = am_file_time(&dk[o], (float)total);
    if (dk[o].an.state == AN_DONE || dk[o].an.state == AN_FAIL ||
        (int32_t)(t_end - now) < (int32_t)(len + 2u * AX_HZ))
        am_place(o, in, len, 0);                          /* the beats are known to the end, or the end draws near */
}
