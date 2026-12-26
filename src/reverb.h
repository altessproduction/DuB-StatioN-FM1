/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the reverb, a momentary send (see reverb.c). The ENV button opens its page; Shift + ENV leaves it.
 * Two kinds share the banks, two engines of their own: ROOM, the
 * Schroeder room below, and SPRING — the same combs whose loop loses its floor (the lows do not recirculate, a
 * one-pole takes them out) and whose return passes two short allpasses, the wire's dispersion, the chirp a spring
 * answer carries. Shift + K1 swaps them. */

#define NREV 6                              /* the reverb's menu rows */
enum { REV_ROOM, REV_DAMP, REV_CUT, REV_Q, REV_DW, REV_TYPE };

static void rev_init(void);
static int rev_turn(int k, int32_t e, int shift);   /* main loop: a knob on the reverb's page; the row, -1 */
static const char *rev_row(int r);
static void rev_value(int r, char *v, uint32_t max);
static int rev_wet_x100(void);              /* the tests read DW back */
static int rev_room_x100(void);             /* ... and ROOM */
static int rev_type(void);                  /* the kind: 0 ROOM, 1 SPRING */
static void reverb_render(float *mix, const float *send, uint32_t n, uint8_t hold);   /* the render */
