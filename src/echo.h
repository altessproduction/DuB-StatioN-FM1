/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the tape echo — DUB-BOX-FM1's delay (the same author's dub box, where it answered the
 * siren every single time), behind the FX button (Shift + FX leaves its page). Nothing owns it: its
 * input is what reaches it, and what reaches it is the dub siren's send (the siren module's ECHO knob
 * scales what its voice hands echo_in each block, and echo_live says the send is up). The tape runs
 * on that alone — no fire gate, no six-second queue: while the siren sings, the echo answers, and
 * when it stops the repeats ring themselves out, then the tape rests. Its knobs — the feedback, the
 * time, the repeats' tone, the drive and the wow — live only on the FX page. The path is DUB-BOX's
 * tape: the time glides to its target (the tape's sag), the read head wanders (a wow and a flutter,
 * ramped across the block), the repeats pass the tone's damping and the soft clip (x - x^3 / 4),
 * warming pass by pass. The feedback's top is the sound-system's: at the 90th share of the knob the
 * loop sits a hair past unity and holds whatever it holds (a dark low sing that never dies), past it
 * the larsen builds, its gain a slow random walk, a hiss seeding it out of silence. The memory is one
 * fixed ring of 743 ms — the reads sit behind the write point, so a hand on TIME never tears what
 * still rings.
 *
 * Two engines share the band (TAPE and PING PONG, two
 * engines rather than modes of one): TAPE, the one head above, both speakers the same; and PING PONG, a
 * second head two times further down the same ring — the input's echo lands left at T, that second
 * head hands it right at 2T, and its return feeds the loop, so the repeats walk T, 2T, 3T across the
 * speakers. No second memory: the FM-1's pool holds one tape, and the doubled read caps the doubled
 * time (T stops at half the ring; a synced time past it clamps). Shift + K4 swaps the engines. */

#define NECH 7                          /* the echo's menu rows (the last one is only shown) */
enum { ECH_FB, ECH_TM, ECH_TN, ECH_SAT, ECH_WF, ECH_MD, ECH_TL };

/* what the siren hands the echo this block (mono, n frames): its voice at its ECHO send's level.
 * siren_render fills it, zeros first, on every call; echo_render takes it */
static float echo_in[APP_BLOCK] PLAT_POOL;

/* the siren's send is up this block (siren_render sets it, zeros it on a pause): the tape turns on
 * it, and on its own ring while it decays */
static uint8_t echo_live;

static void echo_init(void);            /* boot: the defaults, then nothing touches them until a knob does */
static int echo_turn(int k, int32_t e, int shift);    /* main loop: a knob turned; the row it changed, -1 none */
static const char *echo_row(int r);
static void echo_value(int r, char *v, uint32_t max);
static int echo_feedback(void);         /* the tests read the settings back */
static int echo_time_ms(void);
static int echo_tone(void);
static int echo_sat_x10(void);
static int echo_wow_x100(void);
static int echo_pp(void);               /* the engine: 0 TAPE, 1 PING PONG (Shift + K4 swaps) */
static int echo_sync(void);             /* the sync: 0 FREE, 1..5 = 1/16, 1/8, 1/4, 1/2, 1 BEAT */
static void echo_render(float *mix, float *cue, uint32_t n, uint8_t hold);   /* the tape, into the program and the headphones */
