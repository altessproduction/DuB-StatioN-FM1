/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the ISO filter, four true bands with a kill switch each (see iso.c). The four first white keys are
 * the kill switches; the GLO button opens the four pages of their knobs (VOL, FREQ, RES, EQ), one band a knob.
 * The same four-band split as DUBSTATION, the same formulas. */

#define ISO_BANDS 4
enum { ISO_V, ISO_F, ISO_Q, ISO_E };     /* the four GLO pages, a page a knob duty */

static void iso_init(void);
static uint8_t iso_kill(uint32_t i);     /* main loop: the band's kill switch was pressed; the new state back */
static uint8_t iso_killed(uint32_t i);
static uint32_t iso_killbits(void);      /* bit i: band i is cut (the LEDs', the tests') */
static int iso_turn(int page, int k, int32_t e);   /* main loop: a knob on an ISO page; the band it moved, -1 */
static const char *iso_page_name(int page);
static const char *iso_band_name(uint32_t i);
static void iso_value(int page, uint32_t i, char *v, uint32_t max);
static void iso_centers_hz(float *c);    /* the four centres as they apply (ordered, clamped): the screen's edges */
static uint8_t iso_neutral(void);        /* nothing to do: all bands alive, every knob at zero */
static void iso_render(float *mix, uint32_t n);    /* the render: the players' bus, in place */
static void iso_curve(const float *fr, uint32_t p, float *band, uint32_t nband, float *tot, uint8_t *kill);
                   /* the response at p log-spaced frequencies: the four bands' dB in band[] (nband >= 4) and
                    * the complex sum of the four in tot[] (DUBSTATION's computeKillResponse sums the complex
                    * responses, never the dB); kill = the kill bits it used */
