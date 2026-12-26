/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the dub siren, DUB-BOX-FM1's voice (the same author's dub box, where the echo answers
 * the siren every single time). The second-to-last black key is the fire key, and the gate is its
 * LEVEL, read in the render from sir_ax_keys (the main loop publishes its scan there): a tap held
 * past any scan sounds — the old edge lived or died with one main-loop pass, and the decks'
 * analysis stalls ate short taps, which is why the echo seemed to answer at random. The voice is
 * DUB-BOX's siren: a 32-bit-phase oscillator the LFO sweeps by octaves, five LFO curves (WAIL the
 * slow up and down, HILO the two tone, RAMP the yelp's charge and snap, SWEEP the fall, SPACE the
 * sample and hold), five waves (SINE, TRIANGLE, SAW, SQUARE, PULSE), the gate's level slewing a
 * unit a sample (~3 ms, no click). The voice goes straight into the program and the headphones,
 * and leaves by two sends only: the ECHO knob hands it to the tape echo (the one behind the FX
 * button), the REVERB knob to the reverb module (the one behind ENV). The LFO button walks the
 * module's two pages: the first press opens the first, the second takes the other, and the third
 * press leaves it — Shift has no part in the walk. Each page gives the four knobs their duties,
 * printed on the page:
 *   page 1, PRESETS:    K1 the préset (DUBSTATION's twelve), K2 the wave, K3 the base pitch, K4 the
 *                       echo's send; Shift + K4 the reverb's send
 *   page 2, MODULATION: K1 the sweep's depth, K2 the LFO's rate, K3 the LFO's curve, K4 the sync;
 *                       Shift + K3 the glide (the slide between two pads),
 *                       Shift + K4 the siren's level
 * While the module's page is open the keyboard is a pad grid — the keymap, 27 bytes
 * (ligne<<4|colonne) in SIR_KEYMAP — each free key's case a pitch of its own, the fire key keeping the
 * module's own pitch; off the page the keys are nobody's. The P and A encoders keep two quick duties on
 * both pages: P loads the préset, A the LFO's rate. A préset is the voice's shape only — its pitch, its
 * sweep, its speed, its waves; the sends, the level, the glide and the echo module's own knobs are not
 * its business. */

#define SIR_KEY 22                      /* the second-to-last black key (the last one is Shift, 25) */

enum { SIW_SIN, SIW_TRI, SIW_SAW, SIW_SQR, SIW_PLS, SIW_N };   /* the waves, DUB-BOX's five */

#define SIR_NPRE 12                     /* the présets, DUBSTATION's twelve */
#define NSIR 11                         /* the pages' rows, five on the first page, six on the second
                                         * (the pages' last rows are the Shift duties) */
enum { SIR_PRE, SIR_WAV, SIR_TON, SIR_ESN, SIR_REV,   /* page 1: the préset, the wave, the base pitch,
                                                       * the echo's send, the reverb's (Shift + K4) */
       SIR_SWP, SIR_SPD, SIR_LFW, SIR_SYN, SIR_GN,     /* page 2: the sweep's depth, the rate, the LFO's
                                                       * curve, the sync, the level (Shift + K4) */
       SIR_GLD };                                     /* page 2 still: the glide (Shift + K3), the slide
                                                       * between two pads */

/* what the siren hands the reverb this block (mono, n frames): its voice, dry, at its REVERB send's
 * level. reverb_render takes it beside the mix's own send; siren_render fills it, zeros first, on
 * every call */
static float sir_send[APP_BLOCK] PLAT_POOL;

/* the keyboard as the last main-loop scan left it (the main loop publishes; the render reads): the
 * fire key's LEVEL, so the gate lives in the audio path where no stall can eat it. The pads' own bus
 * carries the scan only while the module's page is open — off it, the keys are nobody's */
static volatile uint32_t sir_ax_keys;
static volatile uint32_t sir_ax_pads;

static void siren_init(void);           /* boot: the defaults, then nothing touches them until a knob does */
static int siren_on(void);
static int siren_page(void);            /* the module's page, 0..1 */
static void siren_page_open(void);      /* the LFO button, from outside: in, at the first page */
static int siren_page_next(void);       /* the LFO button, on the module: one page further; 0 means it
                                         * walked past the second and the module is left */
static const char *siren_page_name(int p);
static int siren_turn(int k, int32_t e, int shift);    /* main loop: a knob turned; the row it changed, -1 none */
static const char *siren_row(int r);
static void siren_value(int r, char *v, uint32_t max);
static int siren_pre(void);             /* the tests read the settings back */
static int siren_wav(void);
static int siren_ton(void);
static int siren_esnd(void);
static int siren_swp(void);
static int siren_spd_x10(void);
static int siren_lfw(void);
static int siren_syn(void);
static int siren_gain_db(void);
static int siren_revsend(void);
static int siren_gld(void);            /* the glide, 0 OFF..10 (Shift + K3 on the MODULATION page) */
static int siren_pad(void);            /* the pad grid's pitch now held (semitones, -1 none) — the
                                        * keymap read */
static void siren_render(float *mix, float *cue, uint32_t n, uint8_t hold);   /* the voice, and the two sends */
