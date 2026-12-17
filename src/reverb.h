/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the reverb, a momentary send (see reverb.c). The ENV button opens its page; Shift + ENV leaves it. */

#define NREV 5                              /* the reverb's menu rows */
enum { REV_ROOM, REV_DAMP, REV_CUT, REV_Q, REV_DW };

static void rev_init(void);
static int rev_turn(int k, int32_t e, int shift);   /* main loop: a knob on the reverb's page; the row, -1 */
static const char *rev_row(int r);
static void rev_value(int r, char *v, uint32_t max);
static int rev_wet_x100(void);              /* the tests read DW back */
static int rev_room_x100(void);             /* ... and ROOM */
static void reverb_render(float *mix, const float *send, uint32_t n, uint8_t hold);   /* the render */
