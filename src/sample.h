/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the sample pads. The 16 white keys play MP3 one-shots from a SAMPLES folder on the stick: the file whose
 * name begins with the pad's number (01..16) is its sample. The keys have no other duty any more: a pad with a
 * sample lights steady, and blinks while its sample plays; a press starts (or restarts) it; up to four samples play
 * at once, a fifth steals the oldest voice.
 *
 * The scan lists /SAMPLES a step a pass from the main loop and opens each matched file once (its tags: where the
 * audio starts); a hit rebuilds the stream straight from what the scan kept, so the first frame decodes at once —
 * the next audio block plays it. Each voice decodes a frame ahead into a two-frame ring (the decks' discipline: the
 * ring's write published whole before its count moves, so the render never reads a half-written frame), and the
 * render mixes the voices into the program at the file's own pitch (linear resample when it is not 44.1 kHz). */

enum { NPADS = 16, N_SV = 4 };         /* the pads; the voices playing at once */
#define SV_RING 4096u                  /* a voice's decoded audio: 93 ms (a power of two: the ring's reads and writes
                                        * mask with SV_RING - 1). The voices' refill reads the stick (a few ms the
                                        * pass waits out, as the decks' reads do): four voices refilling a hop apart
                                        * spread one read every ~26 ms, and the ring rides out the screen's redraws
                                        * (20-40 ms) without a dry frame */

static void sample_scan_start(void);   /* the stick arrived: the scan begins */
static void sample_reset(void);        /* the stick is gone: nothing loaded, nothing playing */
static void sample_scan_step(void);    /* main loop: the folder's listing, a step a pass */
static void sample_voices_step(void);  /* main loop: each voice one frame ahead */
static void sample_render(float *mix, float *cue, uint32_t n, uint8_t hold);   /* the render */
static void sample_hit(uint32_t pad);  /* main loop: pad pressed (0..15) */
static uint8_t sample_loaded(uint32_t pad);
static uint8_t sample_playing(uint32_t pad);
static uint32_t sample_playing_bits(void);     /* bit i: pad i plays (the scenario's reads) */
static uint8_t sample_count(void);     /* how many pads got a file (the screen's line) */
static uint8_t sample_done(void);      /* 1 once the scan came to its end (either way) */
