/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN for the M-VAVE FM-1: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c).
 * Two decks play MP3 files from a USB stick; a playlist runs on its own, each track beat-matched to the next. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "DuBStatioN"
#define APP_SPLASH_RGB RGB(242, 120, 72)
#define APP_SPLASH                        /* the logo at boot: app_splash draws it (src/logo.h), instead of the name */
#define APP_BLOCK 256u                    /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_CANVAS_PX (240u * 80u)        /* one 240 x 80 strip of the screen at a time: the screen is drawn in three */
#define APP_USB_ROUTE                    /* the computer's USB audio (fm1.toml usb_audio_out, the port in COMPUTER mode) is the
                                          * app's input: app_render reads it with plat_usb_audio_in() and puts it in the players'
                                          * bus, before the ISO filter, instead of a mix after the render */

/* the main loop's work between two frames: the stick, the decoders, the analysis, the automix */
#define APP_LOOP
void app_loop(void);

/* the store: the app's settings and the panel calibration (the platform's), and their flash offsets */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u}

/* the contract: the platform calls these */
void app_init(void);                      /* boot: the engine, then the saved settings (or defaults) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt: n stereo frames, 24-bit */
void app_panic(void);                     /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                   /* the first screen, after the splash */
void app_frame(void);                     /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);                /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on the screen and to a screen reader */
void app_splash(void);                    /* the first screen: the logo (APP_SPLASH, before app_ui_init) */

/* the host simulator's checks and commands (host/plat_host.c: "expect", and the app's own script lines) */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
#define APP_HOST_CMD
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d);
