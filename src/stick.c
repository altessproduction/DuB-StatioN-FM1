/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the USB stick. The port is a host while the app runs (fm1.toml's usb_host and usb_host_msc:
 * felucca-bsp's bulk-only mass storage, the stick library's FAT reader), unless the saved settings keep it for a
 * computer. The mount is tried again and again while a device is there, a second and a half apart: it blocks the
 * main loop for as long as the enumeration takes, and nothing plays meanwhile. Main loop only: the reads are
 * synchronous. The app learns of a change through stk_event, once. */

enum { STK_EV_NONE, STK_EV_HERE, STK_EV_GONE, STK_EV_BAD };

static fm1_stick stk;                   /* the mounted stick: its FAT, with one sector cache every stream shares */
static uint8_t stk_state, stk_event;
static int stk_why;                     /* the last mount's answer, for the screen */
static uint32_t stk_try_ms, stk_reads, stk_bytes;

static uint8_t stick_ready(void) { return stk_state == STK_READY; }

static void stick_poll(void)
{
    uint32_t now = plat_ms();
    int r;
    if (set.usb_pc) {
        if (stk_state != STK_OFF) {
            stk_state = STK_OFF;
            stk_event = STK_EV_GONE;
        }
        return;
    }
    if (!fm1_stick_present()) {
        if (stk_state == STK_READY || stk_state == STK_BAD)
            stk_event = STK_EV_GONE;
        stk_state = STK_LOOKING;
        return;
    }
    if (stk_state == STK_READY || now - stk_try_ms < 1500u)
        return;
    stk_try_ms = now;
    r = fm1_stick_mount(&stk);
    if (r == FM1_STICK_OK) {
        stk_state = STK_READY;
        stk_event = STK_EV_HERE;
    } else {
        if (stk_state != STK_BAD)
            stk_event = STK_EV_BAD;
        stk_state = STK_BAD;
        stk_why = r;
    }
}
