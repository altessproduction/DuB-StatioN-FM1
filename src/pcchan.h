/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the computer's channel (see pcchan.c). While the port is the computer's, the HOME page's four knobs
 * are its four controls: the volume, the LOW, the HIGH and the DJ filter of whatever the computer sends. */

static void pc_hands(uint8_t fader, int8_t lo, int8_t hi, int8_t filt);
                                            /* the main loop: the channel's values as the knobs left them */
static void pc_block(const int32_t *in, float *mix, uint32_t n, float base);
                                            /* the render: the computer's 24-bit stereo in, through the channel,
                                             * added to the players' bus; the meter's peaks taken after it all */
static int pc_lvl(int ch);                  /* the meter's bar, per-mille of full scale, a channel each */
static int pc_peak(int ch);                 /* ... and its peak, held then falling */
