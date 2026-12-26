/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN for the M-VAVE FM-1: two decks play MP3 from a USB stick, and a playlist runs on its own, each track
 * beat-matched into the next. fm1-base is the platform (MPL-2.0).
 *
 * This file is the app: the platform's unity build includes it after the screen (device/gfx.c), and it includes the
 * engine, in turn, each part after the ones it needs. The controls: deck A
 * and deck B, KNOB1 and KNOB3 their faders, KNOB2 and KNOB4 their low EQ (Shift held: the high EQ and the DJ filter),
 * PRESETS and ALGORITHM their nudges, SEL the track list and SAVE what is highlighted there (the automix off: SAVE
 * loads it on deck A, Shift+SAVE on deck B, each deck the user's alone), HOME the settings,
 * OCT- and OCT+ the headphone cue, ARP the mix at once, PLAY (or Op1, the lowest black key) pause and go on. The
 * four first white keys are the ISO filter's kill switches (GLO opens their four pages of knobs: VOL, FREQ, RES and
 * EQ, Shift+GLO out), the last two white keys the two momentary sends (the last throws the program into the echo,
 * the one before it into the reverb, while held), the second-to-last black key the dub siren's fire key (it sounds
 * while held), the LFO button
 * the walk through its two pages (the third press leaves them), the FX button the echo module's, the ENV button the
 * reverb's (Shift+ENV out).
 *
 * The screen is three 240 x 80 strips. A strip is drawn again when its part changed: the two decks' every half
 * second, the first for a message or a change of state (one costs the main loop 20 to 40 ms on the device). */

#include "app.h"
#include "src/ax.h"
#include "src/automix.h"

static settings_t set;
static uint8_t set_dirty;                /* changed since the last save: SAVE is lit */

/* the render's two buses (the mix, and what goes to the headphones), and the pause and MASTER gains as it applies
 * them */
static float ax_mix[2u * APP_BLOCK] PLAT_POOL;
static float ax_cue[2u * APP_BLOCK] PLAT_POOL;
static float ax_pg, ax_gain;
static uint32_t pc_rings[3072] PLAT_POOL;      /* the USB audio's rings, lent to the platform while the computer streams
                                                * (fm1.toml usb_audio_mem = "app": the input's 2 KB, then the output's 8 KB
                                                * — plat_usb_audio_mem_bytes() says it: 10,240 today — in the audio area,
                                                * not the RAM apps count on); without them what the computer plays is dropped */
static const float PC_GAIN[10] = {            /* the computer's input at its attenuation: 0 dB, then 3 dB a step, muted at 9 */
    1.0f, 0.7079f, 0.5012f, 0.3548f, 0.2512f, 0.1778f, 0.1259f, 0.0891f, 0.0631f, 0.0f
};
static const char *const PC_ATT_NAME[10] = {  /* the same on the settings page */
    "0 dB", "-3 dB", "-6 dB", "-9 dB", "-12 dB", "-15 dB", "-18 dB", "-21 dB", "-24 dB", "MUTED"
};

/* the ISO graph's own memory (the screen draws the filter's curve and, under it, the sound that goes through it):
 * the ISR keeps the players' mono'd bus coming, the main loop reads the latest 256 and tracks them with a Goertzel
 * over the same log-spaced frequencies the curve uses, smoothed the way an analyser's would be */
typedef struct {
    float ring[512];                     /* the ISR's side: the last two blocks, written whole */
    volatile uint32_t wr;                /* how many frames have gone by, free-running */
    float buf[256];                      /* the main loop's copy (under the lock, so nothing tears) */
    uint32_t rd;                         /* which copy this is (wr at the time) */
    float db[48];                        /* the smoothed spectrum, dB, a point of the curve's grid */
    uint8_t has;
} spec_t;
static spec_t spec PLAT_POOL;
static volatile int32_t mx_pk[2];      /* the master's meter: a block's peak, per-mille of full scale, a channel
                                        * each (the render writes, the screen reads) */

#include "stick/msc.c"
#define rd16 fat_rd16                      /* the platform's own rd16 and rd32 come later in this unit */
#define rd32 fat_rd32
#include "stick/fat_ro.c"
#undef rd16
#undef rd32
#include "stick/fm1_stick.c"
#include "src/stick.c"

#define MINIMP3_NO_SIMD
#define MP3D_SCRATCH_STORAGE             /* the decoder's work space (12 KiB) in ordinary RAM: the pool keeps its 8 KiB of headroom */
#define MINIMP3_IMPLEMENTATION
#define memmove ax_move                    /* the FM-1 has no libc: the move that handles overlap */
#include "minimp3/minimp3.h"
#undef memmove

#include "src/mp3.c"
#include "src/analysis.c"
#include "src/deck.c"
#include "src/browser.c"
#include "src/automix.c"
#include "src/echo.h"
#include "src/echo.c"
#include "src/siren.h"
#include "src/siren.c"
#include "src/iso.h"
#include "src/iso.c"
#include "src/reverb.h"
#include "src/reverb.c"
#include "src/pcchan.h"
#include "src/pcchan.c"
#include "src/logo.h"

/* the boot screen: the logo, one 240 x 80 strip of the canvas at a time (APP_CANVAS_PX). The black
 * pixels are skipped — the screen is already black, and the boot test counts the lit ones */
void app_splash(void)
{
    uint32_t s, x, y;
    for (s = 0; s < LOGO_H / LOGO_STRIP; s++) {
        cv_begin(LOGO_W, LOGO_STRIP, LOGO_PAL[0]);
        for (y = 0; y < LOGO_STRIP; y++)
            for (x = 0; x < LOGO_W; x += 2) {
                uint8_t b = LOGO_PIX[(s * LOGO_STRIP + y) * (LOGO_W / 2) + x / 2];
                if (b & 15u)
                    cv_pset((int32_t)x, (int32_t)y, LOGO_PAL[b & 15u]);
                if (b >> 4)
                    cv_pset((int32_t)x + 1, (int32_t)y, LOGO_PAL[b >> 4]);
            }
        cv_blit(0, s * LOGO_STRIP);
    }
}


/* ---------------------------------------------------------------- settings --- */

static void settings_defaults(void)
{
    memset(&set, 0, sizeof set);
    set.magic = SET_MAGIC;
    set.automix = 1;
    set.mix_len = 2;                     /* sixteen beats */
    set.keylock = 1;
    set.max_tempo = 1;                   /* eight per cent */
    set.fade_law = 0;                    /* equal power */
    set.bass_swap = 1;
    set.tempo_auto = 1;
    set.bpm10 = 1200;
}

static int settings_ok(void)
{
    return set.magic == SET_MAGIC && set.automix <= 1u && set.mix_len < N_MIX && set.keylock <= 1u &&
           set.max_tempo < N_MAX_TEMPO && set.fade_law <= 1u && set.bass_swap <= 1u && set.split <= 1u &&
           set.repeat <= 1u && set.usb_pc <= 2u && set.tempo_auto <= 1u && set.bpm10 >= 300 && set.bpm10 <= 3000 &&
           set.pc_att <= 9u;
}

static void settings_load(void)          /* the saved settings, or the defaults when there are none or they are wrong */
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || !settings_ok())
        settings_defaults();
}

void app_init(void)
{
    settings_load();
#ifdef APP_USB_ROUTE
    plat_usb_audio_route(1);             /* the computer's audio is the app's input (app_render puts it in the players' bus,
                                          * before the ISO), not a mix after the render */
#endif
    if (plat_usb_audio_mem_bytes() <= sizeof pc_rings) {   /* the USB audio ring, lent from the audio area: app_init runs
                                          * before the platform starts the USB port (main_fm1.c), so no stream can be under
                                          * way and the lend needs no interrupt masked (a lend during a stream would) */
        memset(pc_rings, 0, sizeof pc_rings);
        plat_usb_audio_mem(pc_rings);
    }
    echo_init();                         /* the echo module's defaults (the FX button's) */
    siren_init();                        /* the siren's defaults, and the ISO's and the reverb's */
    iso_init();
    rev_init();
}

static void settings_save(void)
{
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
        set_dirty = 0;
        app_say("SAVED", "");
    } else {
        app_say("SAVING", "REFUSED");
    }
}

/* --------------------------------------------------------------------- UI --- */

enum { PG_DECKS, PG_LIST, PG_SET, PG_SIREN, PG_ECHO, PG_REV, PG_ISOV, PG_ISOF, PG_ISOQ, PG_ISOE };

/* the ISO's four pages sit together: GLO walks them, Shift+GLO leaves. The page's knob duty, by its index */
static int pg_iso(int pg)
{
    switch (pg) {
    case PG_ISOV: return ISO_V;
    case PG_ISOF: return ISO_F;
    case PG_ISOQ: return ISO_Q;
    case PG_ISOE: return ISO_E;
    }
    return -1;
}

#define STRIP_H 80u
#define LIST_ROWS 7u                     /* lines of the list a screen shows */
#define SET_ROWS 8u                      /* rows of the settings a screen shows */

/* the controls by their names in plat.h, in its order */
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                         "PLAY", "REC", "OCT-", "OCT+"};
/* (the decks' states are no longer written on the page: the row's bar, the run mark and the LEDs tell them) */

static const uint8_t WK[] = PLAT_WHITE_KEYS;      /* the keyboard's white keys, left to right; the four first are
                                                   * the ISO's kill switches */
#define WK_N (sizeof WK / sizeof *WK)
#define ECH_SEND_KEY WK[WK_N - 1u]                /* the last white key: the program's send into the echo, held */
#define RVB_SEND_KEY WK[WK_N - 2u]                /* the one before it: the send into the reverb, held */
static volatile uint32_t ax_send_keys;            /* the two sends' gate: the last scan's keys, as the siren's —
                                                   * a tap held past any scan still sends, no stall can eat it */

enum { SR_AUTOMIX, SR_LEN, SR_KEY, SR_MAXT, SR_FADE, SR_BASS, SR_OUT, SR_TAUTO, SR_TEMPO, SR_REPEAT, SR_USB,
       SR_PCGAIN, N_SROW };
enum { USB_STICK, USB_COMPUTER, USB_CARD };           /* the USB row's three: the stick's decks, the computer's audio
                                                       * over the port as a device, or a sound card's (the port a host
                                                       * taking its isochronous IN; usb_host.c's audio session) */
static const char *const SROW_NAME[N_SROW] = {
    "AUTOMIX", "LENGTH", "KEY", "TEMPO CAP", "FADE", "BASS", "OUTPUT", "AUTO TEMPO", "TEMPO", "REPEAT", "USB",
    "COMPUTER"
};

static struct {
    char msg[2][24];                     /* a short message over the header */
    uint32_t msg_until;
    uint32_t keys, btn;                  /* held at the last input */
    uint8_t page;
    uint16_t sel, top;                   /* the list: the line highlighted, the first one shown */
    uint16_t seen;                       /* ... and how many lines it had when it was drawn */
    uint8_t srow, stop;                  /* the settings: the row highlighted, the first one shown */
    uint8_t dirty;                       /* bit s: strip s is to be drawn again */
    uint32_t drawn;                      /* when the decks were last drawn */
    uint8_t fader[2];                    /* each deck's fader, 0 .. 100 */
    int8_t eq_lo[2], eq_hi[2];           /* ... its low and high shelves, dB: -12 .. 12 */
    int8_t filt[2];                      /* ... its filter, -16 (low) .. 16 (high): 0 is off */
    uint8_t pc_fader;                    /* the computer channel's fader (the port in COMPUTER mode), 0 .. 100 */
    int8_t pc_lo, pc_hi, pc_filt;        /* its shelves, dB: -12 .. 12, and its filter, -16 .. 16: 0 is off */
    uint8_t cue[2];                      /* 1: to the headphones */
    uint8_t usb_on;                      /* the port was given its side */
    uint8_t was_over;                    /* the playlist was over at the last look */
    uint32_t ledk;                       /* the keys' LED mask of the last scan (expect keylit.<key>) */
} ui;

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[ANN_MAX + 1];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.dirty |= 1u;
    if (ann_on()) {                          /* and to a screen reader (announce.c) */
        t[0] = 0;
        ax_cat(t, ui.msg[0], sizeof t);
        if (ui.msg[1][0]) {
            ax_cat(t, " ", sizeof t);
            ax_cat(t, ui.msg[1], sizeof t);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* s, cut short enough to be w pixels wide in f (the end of a long name is not shown) */
static void fit(char *dst, const char *s, int32_t w, const felucca_font_t *f)
{
    uint32_t n = ax_len(s);
    if (n > AX_NAME + 15u)
        n = AX_NAME + 15u;
    memcpy(dst, s, n);
    dst[n] = 0;
    while (n && text_w(f, dst) > w) {
        n--;
        dst[n] = 0;
    }
}

static const char *stick_text(void)
{
    if (set.usb_pc == USB_COMPUTER)
        return "USB: COMPUTER";
    if (set.usb_pc == USB_CARD)
        return "USB: CARD";
    if (stk_state == STK_READY)
        return stk.fat.label[0] ? stk.fat.label : "USB STICK";
    if (stk_state == STK_BAD)
        return "STICK UNREADABLE";
    if (stk_state == STK_LOOKING)
        return "NO STICK";
    return "";
}

/* why the stick could not be mounted, in a word or two (fat_ro.h's FAT_ERR_*, fm1_stick.h's FM1_STICK_*) */
static const char *stick_why(void)
{
    switch (stk_why) {
    case FAT_ERR_NO_VOLUME:
        return "FAT32 EXPECTED";
    case FAT_ERR_FAT12:
        return "FAT12 UNREAD";
    case FAT_ERR_BPS:
        return "UNKNOWN SECTOR";
    case FAT_ERR_READ:
        return "READ ERROR";
    case FM1_STICK_UNUSABLE:
        return "UNRECOGNISED";
    default:
        return "UNREADABLE";
    }
}

static void deck_title(int i, char *dst, uint32_t max)   /* its ID3 title, else its file's name */
{
    const deck_t *d = &dk[i];
    ax_cpy(dst, d->info.title[0] ? d->info.title : (d->track < pl_n ? pl[d->track].name : ""), max);
}

/* what a screen reader that has just started listening hears: the whole page */
static void speak(void)
{
    char t[ANN_MAX + 1], v[AX_NAME];
    if (ann_on() && ann_where()) {
        t[0] = 0;
        ax_cat(t, APP_NAME ". ", sizeof t);
        if (ui.page == PG_LIST) {
            ax_cat(t, "LIST ", sizeof t);
            ax_cat(t, bl_path, sizeof t);
        } else if (ui.page == PG_SET) {
            ax_cat(t, "SETTINGS ", sizeof t);
            ax_cat(t, SROW_NAME[ui.srow < N_SROW ? ui.srow : 0], sizeof t);
            ax_cat(t, " ", sizeof t);
        } else {
            ax_cat(t, pl_on ? pl_title : "NO PLAYLIST", sizeof t);
        }
        ax_cat(t, ". ", sizeof t);
        if (ui.page == PG_SET) {
            ax_cat(t, ui.msg[0], sizeof t);
        } else {
            deck_title(0, v, sizeof v);
            ax_cat(t, "A: ", sizeof t);
            ax_cat(t, v, sizeof t);
            ax_cat(t, ". ", sizeof t);
            deck_title(1, v, sizeof v);
            ax_cat(t, "B: ", sizeof t);
            ax_cat(t, v, sizeof t);
        }
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

/* ---------------------------------------------------------------- the hands --- */

/* the faders and the cue, written to the decks each pass: a deck that was reset (the next track put on it) finds
 * its fader where the hand left it */
static void hands(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        float f = (float)ui.fader[i] * 0.01f;
        uint32_t fl = plat_lock();
        dk[i].vol = f * f;                /* an audio taper: the top of the travel is where it acts */
        dk[i].held = ui.fader[i] == 0;
        dk[i].cue = ui.cue[i];
        plat_unlock(fl);
    }
    pc_hands(ui.pc_fader, ui.pc_lo, ui.pc_hi, ui.pc_filt);   /* the computer channel's, the same pass */
}

static void tone(int i)
{
    deck_set_eq(&dk[i], (float)ui.eq_lo[i], (float)ui.eq_hi[i]);
    deck_set_filter(&dk[i], ui.filt[i] ? (float)ui.filt[i] / 16.0f : 0.0f);
}

/* ---------------------------------------------------------------- the list --- */

static uint16_t list_lines(void)          /* the listing, and a way up when it is not the root */
{
    uint16_t n = bl_n;
    if (bl_clus)
        n = (uint16_t)(n + 1u);
    return n;
}

static int list_is_up(uint16_t line)
{
    return bl_clus && line == 0;
}

static uint16_t list_at(uint16_t line)
{
    return (uint16_t)(line - (bl_clus ? 1u : 0u));
}

static void list_scroll(int32_t e)
{
    int32_t n = (int32_t)list_lines();
    if (n <= 0 || !e)
        return;
    ui.sel = (uint16_t)clamp((int32_t)ui.sel + e, 0, n - 1);
    if ((int32_t)ui.sel < (int32_t)ui.top)
        ui.top = ui.sel;
    else if ((int32_t)ui.sel >= (int32_t)ui.top + (int32_t)LIST_ROWS)
        ui.top = (uint16_t)(ui.sel - LIST_ROWS + 1u);
    ui.dirty = 7u;
}

/* the folder listed, as the playlist is named when it is a folder's tracks */
static void folder_title(char *dst, uint32_t max)
{
    const char *b = ax_base(bl_path);
    ax_cpy(dst, b[0] ? b : "ROOT", max);
}

static void list_start(void)              /* the list page opens: the stick's root when nothing is listed */
{
    if (!bl_done && !bl_busy && !bl_err && stick_ready())
        bl_begin(0, 0);
    ui.dirty = 7u;
}

/* a line of the list: a folder is browsed (SEL) or played as a playlist (SAVE), a list or a file plays. play: SAVE */
static void list_take(int play)
{
    char name[AX_NAME], title[AX_NAME];
    uint16_t i;
    uint32_t c, s;
    uint8_t kind;
    if (ui.sel >= list_lines())
        return;
    if (list_is_up(ui.sel)) {
        if (!play) {
            bl_begin(bl_parent, "..");
            ui.sel = ui.top = 0;
            ui.dirty = 7u;
        }
        return;
    }
    i = list_at(ui.sel);
    kind = bl_kind(i);
    c = bl_cluster(i);
    s = bl_size(i);
    ax_cpy(name, bl_name(i), sizeof name); /* the listing may be started again below */
#ifdef PLAT_HOST
    printf("list_take sel %u kind %u name %s\n", (unsigned)ui.sel, (unsigned)kind, name);
#endif
    if (kind == BL_DIR && !play) {
        bl_begin(c, name);
        ui.sel = ui.top = 0;
        ui.dirty = 7u;
        return;
    }
    app_say("PLAYLIST", "PLAYING...");
    if (kind == BL_LIST)
        pl_begin_m3u(c, s, bl_clus, name);
    else if (kind == BL_DIR)
        pl_begin_dir(c, 0u, name);
    else {
        folder_title(title, sizeof title);
        pl_begin_dir(bl_clus, c, title);  /* its folder's tracks, from the one chosen */
    }
}

/* ---------------------------------------------------------------- settings --- */

static void srow_value(uint8_t r, char *v, uint32_t max)
{
    uint8_t k;
    switch (r) {
    case SR_AUTOMIX:
    case SR_TAUTO:
    case SR_REPEAT:
        ax_cpy(v, (r == SR_AUTOMIX ? set.automix : r == SR_TAUTO ? set.tempo_auto : set.repeat) ? "YES" : "NO", max);
        break;
    case SR_LEN:
        k = set.mix_len < N_MIX ? set.mix_len : 0;
        ax_int(v, MIX_BEATS[k]);
        ax_cat(v, " BEATS", max);
        break;
    case SR_KEY:
        ax_cpy(v, set.keylock ? "LOCKED" : "VINYL", max);
        break;
    case SR_MAXT:
        k = set.max_tempo < N_MAX_TEMPO ? set.max_tempo : 0;
        ax_int(v, MAX_TEMPO[k]);
        ax_cat(v, " %", max);
        break;
    case SR_FADE:
        ax_cpy(v, set.fade_law ? "LINEAR" : "EQUAL PWR", max);
        break;
    case SR_BASS:
        ax_cpy(v, set.bass_swap ? "SWAPPED" : "CONTINUE", max);
        break;
    case SR_OUT:
        ax_cpy(v, set.split ? "PHONES RIGHT" : "STEREO", max);
        break;
    case SR_TEMPO:
        ax_fix1(v, set.bpm10);
        break;
    case SR_USB:
        ax_cpy(v, set.usb_pc == USB_COMPUTER ? "COMPUTER" : set.usb_pc == USB_CARD ? "USB CARD" : "USB STICK", max);
        break;
    case SR_PCGAIN:
        ax_cpy(v, PC_ATT_NAME[set.pc_att], max);
        break;
    }
}

static void usb_set(uint8_t mode)         /* the port's side: the stick's, the computer's, or the card's (the settings page) */
{
    set.usb_pc = mode <= USB_CARD ? mode : USB_STICK;
    plat_usb_host_audio(mode == USB_CARD);           /* the card's ask first: the host probe takes it as the device */
    plat_usb_host(mode != USB_COMPUTER);             /* stick and card: the port is a host; computer: its device */
    ui.dirty = 7u;
}

static void settings_change(uint8_t r, int d)
{
    char v[24];
    switch (r) {
    case SR_AUTOMIX:
        set.automix ^= 1u;
        break;
    case SR_LEN:
        set.mix_len = (uint8_t)clamp((int32_t)set.mix_len + d, 0, (int32_t)N_MIX - 1);
        break;
    case SR_KEY:
        set.keylock ^= 1u;
        break;
    case SR_MAXT:
        set.max_tempo = (uint8_t)clamp((int32_t)set.max_tempo + d, 0, (int32_t)N_MAX_TEMPO - 1);
        break;
    case SR_FADE:
        set.fade_law ^= 1u;
        break;
    case SR_BASS:
        set.bass_swap ^= 1u;
        break;
    case SR_OUT:
        set.split ^= 1u;
        break;
    case SR_TAUTO:
        set.tempo_auto ^= 1u;
        break;
    case SR_TEMPO:
        set.bpm10 = (int16_t)clamp((int32_t)set.bpm10 + 5 * d, 300, 3000);   /* half a beat a minute */
        break;
    case SR_REPEAT:
        set.repeat ^= 1u;
        break;
    case SR_USB:
        usb_set((uint8_t)((set.usb_pc + (d > 0 ? 1u : 2u)) % 3u));   /* the three round the row */
        break;
    case SR_PCGAIN:                       /* a turn: one step of 3 dB, louder clockwise */
        set.pc_att = (uint8_t)clamp((int32_t)set.pc_att + (d > 0 ? -1 : 1), 0, 9);
        break;
    }
    set_dirty = 1;
    srow_value(r, v, sizeof v);
    app_say(SROW_NAME[r], v);
}

static void settings_scroll(void)
{
    if (ui.srow < ui.stop)
        ui.stop = ui.srow;
    else if (ui.srow >= ui.stop + SET_ROWS)
        ui.stop = (uint8_t)(ui.srow - SET_ROWS + 1u);
    if (ui.stop + SET_ROWS > N_SROW)
        ui.stop = (uint8_t)(N_SROW - SET_ROWS);
}

static void settings_turn(int k, int32_t e)
{
    char v[24];
    if (k == EN_SELECT) {
        ui.srow = (uint8_t)clamp((int32_t)ui.srow + e, 0, (int32_t)N_SROW - 1);
        settings_scroll();
        srow_value(ui.srow, v, sizeof v);
        app_say(SROW_NAME[ui.srow], v);
    } else {
        settings_change(ui.srow, k == EN_ALGO ? 1 : -1);
    }
    ui.dirty = 7u;
}

/* ---------------------------------------------------------------- the controls --- */

static void play_pause(void)
{
    if (pl_busy)
        return;
    if (set.automix && (!am_open || am_over)) {    /* the automix's: PLAY starts the playlist it has. The decks
                                                    * the user drives by hand (the automix off) know no playlist:
                                                    * PLAY pauses the whole unit, their sound and their clocks */
        if (pl_on) {
            ui.page = PG_DECKS;
            ui.dirty = 7u;
            app_say("PLAY", pl_title);
            am_start();
        } else {
            app_say("PLAYLIST", "NONE");
        }
        return;
    }
    am_hold = !am_hold;
    app_say(am_hold ? "PAUSE" : "PLAY", set.automix ? pl_title : "");
    ui.dirty = 1u;
}

static void nudge_say(int i)
{
    char v[16];
    float x = (am_trim[i] - 1.0f) * 1000.0f;
    ax_int(v, (int32_t)(x >= 0.0f ? x + 0.5f : x - 0.5f));
    app_say(i ? "NUDGE B" : "NUDGE A", v);
}

static void knob(int i, int what, int32_t e)   /* a deck's fader (0), its low shelf (1), its high shelf (2), its filter (3) */
{
    char v[24], t[8];
    int32_t n;
    switch (what) {
    case 0:
        ui.fader[i] = (uint8_t)clamp((int32_t)ui.fader[i] + 2 * e, 0, 100);
        ax_int(v, ui.fader[i]);
        app_say(i ? "FADER B" : "FADER A", v);
        break;
    case 1:
    case 2:
        n = clamp((int32_t)(what == 1 ? ui.eq_lo[i] : ui.eq_hi[i]) + e, -12, 12);
        if (what == 1)
            ui.eq_lo[i] = (int8_t)n;
        else
            ui.eq_hi[i] = (int8_t)n;
        tone(i);
        ax_int(v, n);
        ax_cat(v, " DB", sizeof v);
        app_say(what == 1 ? (i ? "LOW B" : "LOW A") : (i ? "HIGH B" : "HIGH A"), v);
        break;
    default:
        ui.filt[i] = (int8_t)clamp((int32_t)ui.filt[i] + e, -16, 16);
        tone(i);
        if (!ui.filt[i]) {
            ax_cpy(v, "OFF", sizeof v);
        } else {
            ax_int(v, ui.filt[i] < 0 ? -(int32_t)ui.filt[i] : (int32_t)ui.filt[i]);
            ax_cpy(t, ui.filt[i] < 0 ? " LOW" : " HIGH", sizeof t);
            ax_cat(v, t, sizeof v);
        }
        app_say(i ? "FILTER B" : "FILTER A", v);
        break;
    }
    ui.dirty |= (uint8_t)(2u << i);
}

/* the computer channel's four knobs on HOME while the port is the computer's: the volume, the LOW, the HIGH, the
 * filter — the decks' own duties, one bank over (the decks are silent: the port is the computer's) */
static void pc_knob(int what, int32_t e)
{
    char v[24];
    switch (what) {
    case 0:
        ui.pc_fader = (uint8_t)clamp((int32_t)ui.pc_fader + 2 * e, 0, 100);
        ax_int(v, ui.pc_fader);
        app_say("VOL", v);
        break;
    case 1:
    case 2:
        if (what == 1)
            ui.pc_lo = (int8_t)clamp((int32_t)ui.pc_lo + e, -12, 12);
        else
            ui.pc_hi = (int8_t)clamp((int32_t)ui.pc_hi + e, -12, 12);
        ax_int(v, what == 1 ? ui.pc_lo : ui.pc_hi);
        ax_cat(v, " DB", sizeof v);
        app_say(what == 1 ? "LOW" : "HIGH", v);
        break;
    default:
        ui.pc_filt = (int8_t)clamp((int32_t)ui.pc_filt + e, -16, 16);
        if (!ui.pc_filt) {
            ax_cpy(v, "OFF", sizeof v);
        } else {
            ax_int(v, ui.pc_filt < 0 ? -(int32_t)ui.pc_filt : (int32_t)ui.pc_filt);
            ax_cat(v, ui.pc_filt < 0 ? " LOW" : " HIGH", sizeof v);
        }
        app_say("FILTER", v);
        break;
    }
    ui.dirty |= 4u;                        /* the knobs' strip: the bars follow */
}

/* the players' transport, the black keys: Op1 and Op6 hold their deck's sound and its place, and let it go
 * again (the LED blinks while it plays), Op2 and Op7 are the cue — a first press memorises where the track is,
 * playing or held, and the play goes on; the presses after it bring the track back to that point and hold it
 * there (Op1 or Op6 lets it go from the point); Shift held with the key erases the point, the track stays where
 * it is —, Op3 and Op8 the pull-up — the sound sweeps backwards, faster to the end, through the echo, and the
 * deck is back at its start. The PLAY button keeps the whole unit's pause — the old Op1 was the same thing
 * twice, the key has the deck's own now (and Op3/Op8's old sync is gone: it never held the beat the way the
 * automix does) */
static void player_play(int i)
{
    deck_t *d = &dk[i];
    uint32_t f;
    uint8_t p;
    if (d->state == DK_READY && !d->on) {      /* a track loaded by hand (the automix off): the deck starts
                                                * from its top, at its file's own speed */
        deck_arm(d, i, am_now() + 512u, 0.0f, 1.0f, set.keylock);
        app_say(i ? "DECK B" : "DECK A", "PLAY");
        ui.dirty = 7u;
        return;
    }
    if (d->state == DK_PLAYING && d->peof) {   /* its file is over: it plays from its top again */
        am_rearm(i, 0.0f, 0);
        app_say(i ? "DECK B" : "DECK A", "PLAY");
        ui.dirty = 7u;
        return;
    }
    if (!d->on || d->state == DK_EMPTY || d->state == DK_LOADING || d->state == DK_DONE) {
        app_say(i ? "DECK B" : "DECK A", "NOTHING TO PLAY");
        return;
    }
    f = plat_lock();
    d->paused = d->paused ? 0u : 1u;
    p = d->paused;
    plat_unlock(f);
    app_say(i ? "DECK B" : "DECK A", p ? "PAUSE" : "PLAY");
    ui.dirty = 7u;
}

/* where a deck's sound is, in file frames: what is heard while it plays or holds, the start it waits at while
 * it is armed or before its time comes (the automix arms a deck ahead of its start), the top before it ever
 * played */
static float player_at(const deck_t *d)
{
    int32_t t;
    if (d->state == DK_PLAYING && d->t0 != NEVER) {
        t = (int32_t)(ax_of - d->t0);
        return t > 0 ? d->ft_start + d->rate * (float)t : d->ft_start;
    }
    if (d->state == DK_ARMED)
        return d->ft_start;
    return 0.0f;
}

static void player_cue(int i, uint8_t shift)
{
    deck_t *d = &dk[i];
    char t[12], v[24];
    float p;
    uint32_t fs = d->an.fs ? d->an.fs : AX_HZ;
    if (!d->on || d->state == DK_EMPTY || d->state == DK_LOADING) {
        app_say(i ? "DECK B" : "DECK A", "NOTHING TO CUE");
        return;
    }
    if (shift) {                                   /* Shift with the key: the point is forgotten, the track stays */
        if (!d->cue_on) {
            app_say(i ? "DECK B" : "DECK A", "NO CUE");
            return;
        }
        d->cue_on = 0u;
        app_say(i ? "DECK B" : "DECK A", "CUE CLEARED");
        ui.dirty = 7u;
        return;
    }
    if (!d->cue_on) {                              /* the first press: the point is taken where the track is, and
                                                      * the play goes on */
        p = player_at(d);
        if (d->peof || (d->an.total_ft && p >= (float)d->an.total_ft))
            p = 0.0f;                              /* the file is over: its top is the point */
        d->cue_ft = (uint32_t)p;
        d->cue_on = 1u;
        ax_time(t, (uint32_t)(p / (float)fs));
        ax_cpy(v, "CUE SET ", sizeof v);
        ax_cat(v, t, sizeof v);
    } else {                                       /* the presses after: back to the point, held there until Op1
                                                      * or Op6 lets it go */
        am_rearm(i, (float)d->cue_ft, 1);
        ax_time(t, d->cue_ft / fs);
        ax_cpy(v, "AT THE CUE ", sizeof v);
        ax_cat(v, t, sizeof v);
    }
    app_say(i ? "DECK B" : "DECK A", v);
    ui.dirty = 7u;
}

/* Op3 and Op8: the pull-up. The deck's own sound sweeps backwards, faster to the end (a tape rewind), and the
 * echo's send takes it — the render turns the program's send on while a deck pulls up, the tape catching the
 * spinback. When the four seconds are over the deck is back at its top and plays. A held deck, a paused one,
 * or one with nothing behind it has nothing to pull up */
static void player_rewind(int i)
{
    deck_t *d = &dk[i];
    uint32_t f, now = ax_of;
    float p;
    if (am_hold || !d->on || d->state != DK_PLAYING || d->paused || d->t0 == NEVER) {
        app_say(i ? "DECK B" : "DECK A", "NOTHING TO REWIND");
        return;
    }
    p = d->ft_start + d->rate * (float)(int32_t)(now - d->t0);
    if (p < (float)MP3_SAMPLES) {
        app_say(i ? "DECK B" : "DECK A", "NOTHING TO REWIND");
        return;
    }
    f = plat_lock();
    d->rew_t0 = now;
    d->rew_p0 = (uint32_t)p;
    d->rew_top = (uint32_t)p;
    d->rew_at = 0xFFFFFFFFu;
    d->rwr = 0;
    d->r_pos = 0.0f;
    d->rew = 1u;
    plat_unlock(f);
    app_say(i ? "DECK B" : "DECK A", "REWIND");
    ui.dirty = 7u;
}

/* the automix off: SAVE (the list's highlighted track) puts it on deck A, Shift+SAVE on deck B — each deck is
 * the user's alone. Whatever the deck did stops (its cue point went with its track), the track loads, and the
 * deck waits at its top until Op1 or Op6 starts it. The two decks may play together, each at its own fader */
static void player_load(int i, uint32_t cluster, uint32_t size)
{
    deck_t *d = &dk[i];
    char t[12], v[24];
    uint32_t fs;
    if (deck_load(d, i, 0xFFFFu, cluster, size) < 0) {
        app_say(i ? "DECK B" : "DECK A", "NOT AN MP3");
        return;
    }
    d->state = DK_READY;                       /* it may play at once: its tempo is not needed for that */
    fs = d->an.fs ? d->an.fs : AX_HZ;
    ax_time(t, (uint32_t)((float)(d->an.total_ft ? d->an.total_ft : d->info.est_frames) / (float)fs));
    ax_cpy(v, "LOADED ", sizeof v);
    ax_cat(v, t, sizeof v);
    app_say(i ? "DECK B" : "DECK A", v);
    ui.dirty = 7u;
}

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), k;
    int32_t e;
    uint8_t shift = (uint8_t)(keys >> 25 & 1u);   /* the highest black key: Shift */
    sir_ax_keys = keys;                            /* the render reads the fire key's LEVEL there: the
                                                    * gate lives in the audio path, a tap held past any
                                                    * scan sounds even when the loop stalls on the decks */
    ax_send_keys = keys;                           /* the two sends' gate, published the same way */
    sir_ax_pads = ui.page == PG_SIREN ? keys : 0u; /* the siren's pads: the scan, on its page only */
    if ((keys >> 1 & 1u) && !(ui.keys >> 1 & 1u))
        player_play(0);                            /* Op1: deck A's play and hold */
    if ((keys >> 3 & 1u) && !(ui.keys >> 3 & 1u))
        player_cue(0, shift);                         /* Op2: deck A's cue */
    if ((keys >> 5 & 1u) && !(ui.keys >> 5 & 1u))
        player_rewind(0);                          /* Op3: deck A's pull-up */
    if ((keys >> 13 & 1u) && !(ui.keys >> 13 & 1u))
        player_play(1);                            /* Op6: deck B's play and hold */
    if ((keys >> 15 & 1u) && !(ui.keys >> 15 & 1u))
        player_cue(1, shift);                         /* Op7: deck B's cue */
    if ((keys >> 17 & 1u) && !(ui.keys >> 17 & 1u))
        player_rewind(1);                          /* Op8: deck B's pull-up */
    {                                              /* the four first white keys are the ISO's kill switches: a
                                                    * press cuts the band or lets it through again */
        uint32_t i;
        for (i = 0; i < ISO_BANDS; i++)
            if ((keys >> WK[i] & 1u) && !(ui.keys >> WK[i] & 1u)) {
                uint8_t cut = iso_kill(i);
                if (pg_iso(ui.page) >= 0)
                    ui.dirty = 7u;                 /* the band's curve, and the hatch, change with it */
                app_say(iso_band_name(i), cut ? "CUT" : "PASS");
            }
    }
    if ((keys >> SIR_KEY & 1u) && !(ui.keys >> SIR_KEY & 1u)) {
        if (ui.page == PG_SIREN)                   /* the second-to-last black key: the render gates the
            ui.dirty = 7u;                         * siren on its level; here only the words and the page */
        app_say("DUB SIREN", "ON");
    } else if (!(keys >> SIR_KEY & 1u) && (ui.keys >> SIR_KEY & 1u)) {
        if (ui.page == PG_SIREN)
            ui.dirty = 7u;
        app_say("DUB SIREN", "OFF");
    }
    {   /* the siren's pads, its module open: the render gates and pitches from the scan itself (the
         * keymap lives in the audio path) — here only the words and the page's refresh at the edges */
        if (ui.page == PG_SIREN) {
            int32_t p = sir_pad_of(keys), q = sir_pad_of(ui.keys);
            if (p != q) {
                ui.dirty = 7u;
                if (p >= 0) {
                    char v[16];
                    ax_cpy(v, "PAD ", sizeof v);
                    ax_int(v + ax_len(v), p);
                    ax_cat(v, " KEYS", sizeof v);
                    app_say("DUB SIREN", v);
                }
            }
        }
    }
    {   /* the two momentary sends: the words follow the siren's fire key, said at press and at release */
        if ((keys >> ECH_SEND_KEY & 1u) && !(ui.keys >> ECH_SEND_KEY & 1u))
            app_say("ECHO SEND", "ON");
        else if (!(keys >> ECH_SEND_KEY & 1u) && (ui.keys >> ECH_SEND_KEY & 1u))
            app_say("ECHO SEND", "OFF");
        if ((keys >> RVB_SEND_KEY & 1u) && !(ui.keys >> RVB_SEND_KEY & 1u))
            app_say("REVERB SEND", "ON");
        else if (!(keys >> RVB_SEND_KEY & 1u) && (ui.keys >> RVB_SEND_KEY & 1u))
            app_say("REVERB SEND", "OFF");
    }
    for (k = 0; k < NB; k++) {                     /* a button pressed: what it does here */
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        switch (k) {
        case B_SEL:
            if (ui.page == PG_LIST)
                list_take(0);
            else {
                ui.page = PG_LIST;
                list_start();
            }
            break;
        case B_HOME:
            ui.page = ui.page == PG_SET ? PG_DECKS : PG_SET;
            ui.dirty = 7u;
            app_say(ui.page == PG_SET ? "SETTINGS" : APP_NAME, "");
            break;
        case B_SAVE:
            if (ui.page == PG_LIST) {
                int q = -3;                    /* -3: not a queue (nothing plays, or the line is not a file) */
                int file = 0;
                if (!list_is_up(ui.sel) && ui.sel < list_lines()
                    && bl_kind(list_at(ui.sel)) == BL_MP3) {
                    file = 1;
                    if (!set.automix)          /* the decks are the user's: the track goes on the deck the
                                                * Shift chooses (deck A, or deck B), playing or not */
                        player_load(shift ? 1 : 0, bl_cluster(list_at(ui.sel)), bl_size(list_at(ui.sel)));
                    else if (am_open)
                        q = am_enqueue(shift ? 1 : 0, bl_cluster(list_at(ui.sel)), bl_size(list_at(ui.sel)));
                }
                if (q == 0)
                    app_say(shift ? "DECK B" : "DECK A", "NEXT TRACK");
                else if (q == -1)
                    app_say(shift ? "DECK B" : "DECK A", "BUSY");
                else if (q == -2)
                    app_say("PLAYLIST", "NOT AN MP3");
                else if (!set.automix && !file)
                    app_say(shift ? "DECK B" : "DECK A", "PICK A TRACK");   /* a folder line holds no track */
                else if (q == -3 && set.automix)
                    list_take(1);              /* idle, or a playlist/folder line: play from here, as before */
            } else
                settings_save();
            break;
        case B_PLAY:
            play_pause();
            break;
        case B_ARP:
            if (am_open && set.automix && !am_over && !am_hold) {
                am_mixreq = 1;
                app_say("MIX", "NOW");
            } else if (am_open && !set.automix) {
                app_say("MIX", "AUTOMIX OFF");
            } else {
                app_say("MIX", "NOTHING TO MIX");
            }
            break;
        case B_OCTDN:
        case B_OCTUP: {
            int i = k == B_OCTDN ? 0 : 1;
            ui.cue[i] ^= 1u;
            app_say(i ? "DECK B" : "DECK A", ui.cue[i] ? "IN THE PHONES" : "OUT OF PHONES");
            break;
        }
        case B_FX:
            if (shift) {                               /* Shift + FX: out of the echo's menu */
                if (ui.page == PG_ECHO) {
                    ui.page = PG_DECKS;
                    ui.dirty = 7u;
                    app_say(APP_NAME, "");
                }
                break;
            }
            ui.page = PG_ECHO;                         /* FX: the dub siren's echo, its knobs */
            ui.dirty = 7u;
            app_say("ECHO", siren_on() ? "SIREN ON" : "SIREN OFF");
            break;
        case B_GLO:
            if (shift) {                               /* Shift + GLO: out of the ISO's pages */
                if (pg_iso(ui.page) >= 0) {
                    ui.page = PG_DECKS;
                    ui.dirty = 7u;
                    app_say(APP_NAME, "");
                }
                break;
            }
            if (pg_iso(ui.page) >= 0) {                /* GLO: the ISO's four pages, one press further */
                int p = pg_iso(ui.page);
                ui.page = p == ISO_E ? PG_DECKS : (uint8_t)(PG_ISOV + p + 1u);
                ui.dirty = 7u;
                app_say(pg_iso(ui.page) >= 0 ? iso_page_name(pg_iso(ui.page)) : APP_NAME, "");
            } else {                                   /* ... and the first press opens them */
                ui.page = PG_ISOV;
                ui.dirty = 7u;
                app_say("ISO", iso_page_name(ISO_V));
            }
            break;
        case B_ENV:
            if (shift) {                               /* Shift + ENV: out of the reverb's page */
                if (ui.page == PG_REV) {
                    ui.page = PG_DECKS;
                    ui.dirty = 7u;
                    app_say(APP_NAME, "");
                }
                break;
            }
            ui.page = PG_REV;                          /* ENV: the reverb's page and its knobs */
            ui.dirty = 7u;
            app_say("REVERB", rev_wet_x100() ? "ON" : "OFF");
            break;
        case B_LFO:
            if (ui.page != PG_SIREN) {                 /* LFO: the dub siren's module, the first of its
                                                        * two pages */
                siren_page_open();
                ui.page = PG_SIREN;
                ui.dirty = 7u;
                app_say("DUB SIREN", siren_page_name(0));
                break;
            }
            if (siren_page_next()) {                   /* one page further; the third press leaves the
                                                        * module, Shift has no part in the walk any more */
                ui.dirty = 7u;
                app_say("DUB SIREN", siren_page_name(siren_page()));
            } else {
                ui.page = PG_DECKS;
                ui.dirty = 7u;
                app_say(APP_NAME, "");
            }
            break;
        default:
            app_say("BOUTON", BTN_NAME[k]);
            break;
        }
    }
    for (k = 0; k < NE; k++) {                     /* an encoder turned */
        if ((e = plat_enc((int)k)) == 0)
            continue;
        if (ui.page == PG_SET && (k == EN_SELECT || k == EN_ALGO || k == EN_PRESET)) {
            settings_turn((int)k, e);
            continue;
        }
        if (ui.page == PG_DECKS && set.usb_pc && k >= EN_K1) {
            pc_knob((int)k - EN_K1, e);    /* the port is the computer's: HOME's four knobs are its channel's */
            continue;
        }
        if (pg_iso(ui.page) >= 0) {                /* the ISO's pages: K1..K4 are the four bands' knob, one duty
                                                    * a page (the page's name says which) */
            int b = iso_turn(pg_iso(ui.page), (int)k, e);
            if (b >= 0) {
                char v[24];
                ui.dirty = 7u;
                iso_value(pg_iso(ui.page), (uint32_t)b, v, sizeof v);
                app_say(iso_band_name((uint32_t)b), v);
            }
            continue;
        }
        if (ui.page == PG_REV) {                   /* the reverb's knobs (Shift takes K2's second duty: DW) */
            int r = rev_turn((int)k, e, shift != 0);
            if (r >= 0) {
                char v[24];
                ui.dirty = 7u;
                rev_value(r, v, sizeof v);
                app_say(rev_row(r), v);
            }
            continue;
        }
        if (ui.page == PG_SIREN) {                 /* the siren module's knobs, the page gives the duties
                                                    * (Shift takes a knob's second duty) */
            int r = siren_turn((int)k, e, shift != 0);
            if (r >= 0) {
                char v[24];
                ui.dirty = 7u;
                siren_value(r, v, sizeof v);
                app_say(siren_row(r), v);
            }
            continue;
        }
        if (ui.page == PG_ECHO) {                  /* the echo's knobs, directly (Shift takes K2's second duty) */
            int r = echo_turn((int)k, e, shift != 0);
            if (r >= 0) {
                char v[24];
                ui.dirty = 7u;
                echo_value(r, v, sizeof v);
                app_say(echo_row(r), v);
            }
            continue;
        }
        switch (k) {
        case EN_SELECT:
            if (ui.page == PG_LIST)
                list_scroll(e);
            break;
        case EN_PRESET:
            am_nudge(0, (int)e);                   /* deck A */
            nudge_say(0);
            break;
        case EN_ALGO:
            am_nudge(1, (int)e);                   /* deck B */
            nudge_say(1);
            break;
        case EN_K1:
            knob(0, shift ? 2 : 0, e);
            break;
        case EN_K2:
            knob(0, shift ? 3 : 1, e);
            break;
        case EN_K3:
            knob(1, shift ? 2 : 0, e);
            break;
        default:
            knob(1, shift ? 3 : 1, e);
            break;
        }
    }
    ui.keys = keys;
    ui.btn = btn;
    plat_play_red(am_open && (am_hold || am_over));
    plat_glow(1);                                  /* the unlit buttons glow, readable in the dark */
    {   /* the four first white keys are the kill switches (the pads have gone): lit while their band passes,
         * blinking while it is cut. The other keys light while held, as they did */
        uint32_t i;
        for (i = 0; i < ISO_BANDS; i++) {
            k &= ~(1u << WK[i]);
            if (!iso_killed(i) || (plat_ms() >> 7 & 1u))
                k |= 1u << WK[i];
        }
    }
    {   /* the players' transport, lit for good — the three keys are found in the dark — and blinking while each
         * one works: Op1 and Op6 while their deck plays, Op2 and Op7 while a cue point is memorised, Op3 and
         * Op8 while the pull-up runs */
        uint32_t i, blink = plat_ms() >> 7 & 1u;
        for (i = 0; i < 2u; i++) {
            uint32_t play = 1u << (i ? 13u : 1u), cue = 1u << (i ? 15u : 3u), pull = 1u << (i ? 17u : 5u);
            const deck_t *d = &dk[i];
            k |= play | cue | pull;
            if (!blink)
                continue;
            if (d->state == DK_PLAYING && !d->paused && !d->rew)
                k &= ~play;
            if (d->cue_on)
                k &= ~cue;
            if (d->rew == 1u)
                k &= ~pull;
        }
    }
    {   /* the two sends and the siren's fire, lit for good — the three keys are found in the dark — and blinking
         * while each one works: a send while its key is held (whatever plays goes into the echo or the reverb,
         * and rings out past the release), the fire while the siren sounds */
        uint32_t blink = plat_ms() >> 7 & 1u;
        k |= 1u << ECH_SEND_KEY | 1u << RVB_SEND_KEY | 1u << SIR_KEY;
        if (blink) {
            if (ax_send_keys >> ECH_SEND_KEY & 1u)
                k &= ~(1u << ECH_SEND_KEY);
            if (ax_send_keys >> RVB_SEND_KEY & 1u)
                k &= ~(1u << RVB_SEND_KEY);
            if (siren_on())
                k &= ~(1u << SIR_KEY);
        }
    }
    ui.ledk = k;
    plat_leds(btn | (set_dirty ? 1u << B_SAVE : 0u)
                  | (ui.page == PG_SIREN ? 1u << B_LFO : 0u) | (ui.page == PG_ECHO ? 1u << B_FX : 0u), k);
}

void app_input_only(void) { input(); }

/* ---------------------------------------------------------------- the main loop --- */

/* what the stick did: it came (its root is the list), went, or could not be read */
static void stick_care(void)
{
    switch (stk_event) {
    case STK_EV_NONE:
        break;
    case STK_EV_HERE:
        bl_begin(0, 0);
        ui.sel = ui.top = 0;
        app_say("USB STICK", stick_text());
        if (!am_open) {
            ui.page = PG_LIST;
        }
        break;
    case STK_EV_GONE:
        bl_n = 0;
        bl_done = bl_busy = bl_more = bl_err = 0;
        bl_clus = bl_parent = 0;
        pl_busy = 0;
        bl_path_go(0);
        app_say("USB STICK", "REMOVED");
        break;
    default:
        app_say("USB STICK", stick_why());
        break;
    }
    stk_event = STK_EV_NONE;
    ui.dirty = 7u;
}

/* the listing and the playlist being read, a step of each; a playlist that is whole starts */
static void ui_work(void)
{
    int r;
    if (bl_busy) {
        bl_step();
        if (ui.page == PG_LIST)
            ui.dirty = 7u;
    }
    if (ui.page == PG_LIST && ui.sel >= list_lines())
        ui.sel = ui.top = 0;
    if (!pl_busy)
        return;
    r = pl_step();
    if (r > 0)
        return;
    if (r == 0) {
        am_start();
        ui.page = PG_DECKS;
        if (am_open)
            app_say("PLAY", pl_title);
        else
            app_say("PLAYLIST", "NO READABLE TRACK");
    } else {
        am_stop();
        app_say("PLAYLIST", "NO TRACK FOUND");
    }
    ui.dirty = 7u;
}

#ifdef PLAT_HOST
#include <stdio.h>
#include <time.h>
static long ax_tus[8];                          /* the main loop's and the frame's costs, the last batch */
static uint32_t ax_tn;
static int ax_trace = 1;                        /* the first pass's steps, printed as they run */
static long ax_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000L + ts.tv_nsec / 1000L;
}
#define AX_TICK(k, call) do { long _a; \
        if (ax_trace) printf("  step %d enter\n", (k)); \
        _a = ax_now(); (call); ax_tus[k] += ax_now() - _a; \
        if (ax_trace) printf("  step %d done\n", (k)); \
    } while (0)
#else
#define AX_TICK(k, call) (call)
#endif

void app_loop(void)
{
#ifdef PLAT_HOST
    if (ax_trace)
        printf("  loop enter usb %d\n", ui.usb_on);
#endif
    if (!ui.usb_on) {
        ui.usb_on = 1;
        plat_usb_host_audio(set.usb_pc == USB_CARD);
        plat_usb_host(set.usb_pc != USB_COMPUTER);   /* the stick's or the card's port (the main loop: it may block) */
    }
    AX_TICK(0, stick_poll());
    AX_TICK(1, am_step());
    AX_TICK(2, am_feed());
    AX_TICK(3, hands());
    AX_TICK(4, stick_care());
    AX_TICK(5, ui_work());
#ifdef PLAT_HOST
    ax_trace = 0;
    if (++ax_tn >= 200u) {
        printf("loop@%u: poll %ld am_step %ld am_feed %ld hands %ld care %ld work %ld | in %ld frame %ld us/200\n",
               (unsigned)plat_ms(), ax_tus[0], ax_tus[1], ax_tus[2], ax_tus[3], ax_tus[4], ax_tus[5],
               ax_tus[6], ax_tus[7]);
        memset(ax_tus, 0, sizeof ax_tus);
        ax_tn = 0;
    }
#endif
}

/* ---------------------------------------------------------------- the screen --- */

static void header(const char *title, const char *right, uint16_t right_c)
{
    int32_t x;
    if (plat_ms() < ui.msg_until && ui.msg[0][0]) {
        x = cv_text(6, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        cv_text(6, 6, &FONT_B, title, C_WHITE);
        if (right[0])
            cv_text(234 - text_w(&FONT_XS, right), 9, &FONT_XS, right, right_c);
    }
    cv_rect(0, 30, 240, 1, C_LINE);
}

/* the MASTER pot, as the page's corner reads it */
static void master_text(char *v, uint32_t max)
{
    char t[8];
    ax_cpy(v, "M:", max);
    ax_int(t, (int32_t)((plat_master() * 100u + 2048u) / 4096u));
    ax_cat(v, t, max);
    ax_cat(v, "%", max);
}

/* one player's row, the photo's: its letter, its track's title, then the track as a box with the played part
 * along its bottom and the time that is left inside it (-m:ss) */
static void deck_row(int i, int32_t y, const deck_t *d)
{
    char t[AX_NAME + 8], v[40];
    uint32_t total = d->an.total_ft ? d->an.total_ft : d->info.est_frames;
    uint32_t fs = d->an.fs ? d->an.fs : AX_HZ;
    uint32_t pos = deck_pos(d);
    int lead = am_role[i] == AM_OUT && d->state == DK_PLAYING && !d->paused;
    int32_t w;

    cv_text(6, y, &FONT_B, i ? "B" : "A", lead ? C_HI : C_GRAY);
    deck_title(i, v, sizeof v);
    fit(t, v[0] ? v : "--", ui.cue[i] ? 154u : 196u, &FONT_S);
    cv_text(30, y + 1, &FONT_S, t, d->state == DK_EMPTY ? C_DIM : C_WHITE);
    if (ui.cue[i])
        cv_text(234 - text_w(&FONT_XS, "PHONES"), y + 2, &FONT_XS, "PHONES", C_AMB);
    cv_rect(0, y + 18, 240, 16, C_DIM);            /* the track's box */
    if (total && d->state != DK_EMPTY) {
        w = (int32_t)((float)pos * 240.0f / (float)total);
        cv_rect(0, y + 30, w, 4, C_AMB);           /* the played part, along the bottom */
        ax_cpy(v, "-", sizeof v);                  /* what is left, inside at the right */
        ax_time(t, (total - pos) / fs);
        ax_cat(v, t, sizeof v);
        cv_text(232 - text_w(&FONT_S, v), y + 18, &FONT_S, v, C_HI);
    }
}

static void decks_head(void)
{
    char t[AX_NAME + 8], v[24];
    if (set.usb_pc != USB_STICK) {                 /* the port is the computer's or the card's: its channel owns the page below */
        header(APP_NAME, set.usb_pc == USB_CARD ? "USB CARD" : "COMPUTER", C_AMB);
        cv_text(6, 36, &FONT_S,
                set.usb_pc == USB_CARD ? "CARD IN, THROUGH THE ISO" : "COMPUTER IN, THROUGH THE ISO", C_GRAY);
    } else {
        master_text(v, sizeof v);
        header(APP_NAME, v, C_HI);
        deck_row(0, 20, &dk[0]);
    }
    {   /* the line under: the tempo the room hears (the deck that leads, at the rate it plays it), how deck A
         * is re-timed, the stick when it is not well, the mix's state */
        int32_t b10 = am_play_bpm10();
        int32_t x = 6;
        if (b10) {
            ax_fix1(t, b10);
            ax_cat(t, " BPM", sizeof t);
            cv_text(6, 60, &FONT_S, t, C_HI);
            x = 6 + text_w(&FONT_S, t) + 10;
        } else if (!set.usb_pc) {
            cv_text(6, 60, &FONT_S, "--", C_DIM);
            x = 26;
        }
        if (!set.usb_pc && dk[0].an.has_grid && (dk[0].state == DK_PLAYING || dk[0].state == DK_ARMED)) {
            float p = ((float)dk[0].rate * (float)AX_HZ / (float)(dk[0].an.fs ? dk[0].an.fs : AX_HZ) - 1.0f) * 100.0f;
            ax_int(v, (int32_t)(p >= 0.0f ? p + 0.5f : p - 0.5f));
            ax_cat(v, " %", sizeof v);
            cv_text(x, 61, &FONT_XS, v, C_GRAY);
        }
        if (!set.usb_pc && stk_state != STK_READY)
            cv_text(120, 61, &FONT_XS, stick_text(), C_AMB);
        if (am_hold)
            ax_cpy(v, "PAUSE", sizeof v);          /* the whole unit holds: the clock and the sound with it */
        else if (am_over)
            ax_cpy(v, "END", sizeof v);
        else if (!am_open)
            ax_cpy(v, dk[0].track != 0xFFFFu || dk[1].track != 0xFFFFu ? "MANUAL" : "NO PLAYLIST", sizeof v);
        else if (am_planned)
            ax_cpy(v, "MIX", sizeof v);
        else if (set.automix) {
            ax_int(v, MIX_BEATS[set.mix_len < N_MIX ? set.mix_len : 0]);
            ax_cat(v, " BEATS", sizeof v);
        } else {
            ax_cpy(v, "NO MIX", sizeof v);
        }
        if (v[0])
            cv_text(234 - text_w(&FONT_S, v), 60, &FONT_S, v, am_open ? C_AMB : C_DIM);
    }
}

/* deck B's row, and its own tempo with how far the automix re-timed it */
static void decks_mid(void)
{
    char v[24];
    const deck_t *d = &dk[1];
    deck_row(1, 2, d);
    if (d->an.has_grid) {
        ax_fix1(v, d->an.bpm10);
        cv_text(6, 42, &FONT_XS, v, C_GRAY);
    }
    if (d->state == DK_PLAYING || d->state == DK_ARMED) {
        float p = ((float)d->rate * (float)AX_HZ / (float)(d->an.fs ? d->an.fs : AX_HZ) - 1.0f) * 100.0f;
        ax_int(v, (int32_t)(p >= 0.0f ? p + 0.5f : p - 0.5f));
        ax_cat(v, " %", sizeof v);
        cv_text(80, 42, &FONT_XS, v, C_GRAY);
    }
}

/* one gauge: the top half of a circle for a track, the needle at the value (-1 left .. +1 right), the duty's
 * letter inside. The decks' four duties are the photo's G L / H F grid */
static void deck_gauge(int32_t cx, int32_t cy, float v, const char *let, uint16_t c)
{
    int32_t k, r = 15;
    float a;
    v = ax_clampf(v, -1.0f, 1.0f);
    for (k = 0; k <= 12; k++) {
        a = FM_PI * (float)k / 12.0f;
        cv_pset(cx - (int32_t)(fm_cosf(a) * r + 0.5f), cy - (int32_t)(fm_sinf(a) * r + 0.5f), C_GRAY);
    }
    cv_text(cx - text_w(&FONT_XS, let) / 2, cy - 12, &FONT_XS, let, C_GRAY);
    a = FM_PI * (0.5f + 0.5f * v);                 /* the needle, from the middle out to the rim: -1 left, +1 right */
    for (k = 2; k < r - 2; k++)
        cv_pset(cx - (int32_t)(fm_cosf(a) * k + 0.5f), cy - (int32_t)(fm_sinf(a) * k + 0.5f), c);
}

/* the players' gauges and the meter, the photo's bottom band: each deck's four duties as arcs (the fader G, the
 * low L, the high H, the filter F — what K1..K4 carry here, Shift doubling them), the SYNC and CUE marks by
 * them (the black keys' work, lit when it is on), the master's level in the middle, each player's run mark at
 * its end (a triangle while it plays, a square while it holds), the sends' words under the meter */
static void deck_gfx(void)
{
    static const char *const GA[4] = { "G", "L", "H", "F" };
    char v[8];
    uint32_t i, k;
    for (i = 0; i < 2u; i++) {
        int32_t x0 = i ? 166 : 34;
        float vv[4];
        vv[0] = ((float)ui.fader[i] - 50.0f) / 50.0f;
        vv[1] = (float)ui.eq_lo[i] / 12.0f;
        vv[2] = (float)ui.eq_hi[i] / 12.0f;
        vv[3] = (float)ui.filt[i] / 16.0f;
        for (k = 0; k < 4u; k++)
            deck_gauge(x0 + (int32_t)(k & 1u) * 28, (k & 2u) ? 76 : 38, vv[k], GA[k], k < 2u ? C_AMB : C_WHITE);
    }
    cv_text(2, 4, &FONT_XS, "SYNC", am_synced[0] && dk[0].synced ? C_AMB : C_GRAY);
    cv_text(2, 40, &FONT_XS, "CUE", dk[0].cue_on ? C_AMB : C_GRAY);
    cv_text(238 - text_w(&FONT_XS, "SYNC"), 4, &FONT_XS, "SYNC", am_synced[1] && dk[1].synced ? C_AMB : C_GRAY);
    cv_text(238 - text_w(&FONT_XS, "CUE"), 40, &FONT_XS, "CUE", dk[1].cue_on ? C_AMB : C_GRAY);
    for (i = 0; i < 2u; i++) {                     /* the master's level, a channel each: ten segments, the top
                                                    * three amber as the hot ones */
        int32_t x = i ? 124 : 106;
        int32_t lit = (mx_pk[i] * 10 + 500) / 1000;
        for (k = 0; k < 10u; k++) {
            int32_t y = 58 - (int32_t)k * 6;
            cv_rect(x, y, 10, 5, (int32_t)k < lit ? (k < 7u ? C_WHITE : C_AMB) : C_LINE);
        }
    }
    for (i = 0; i < 2u; i++) {                     /* the run marks: a triangle while the player runs, a square
                                                    * while it holds */
        int on = dk[i].on && dk[i].state == DK_PLAYING && !dk[i].paused;
        int32_t x = i ? 220 : 8;
        uint16_t c = on ? C_AMB : C_GRAY;
        if (on)
            for (k = 0; k < 10u; k++)              /* the triangle, its point at the right */
                cv_rect(x, 62 + (int32_t)k, 9 - 2 * (int32_t)(k > 4u ? k - 5u : 4u - k), 1, c);
        else
            cv_rect(x, 62, 10, 10, c);
    }
    ax_cpy(v, "ECH", sizeof v);
    cv_text(94, 63, &FONT_XS, v, ui.keys >> ECH_SEND_KEY & 1u ? C_AMB : C_GRAY);
    cv_text(120, 63, &FONT_XS, "|", C_LINE);
    cv_text(130, 63, &FONT_XS, "REV", ui.keys >> RVB_SEND_KEY & 1u ? C_AMB : C_GRAY);
}

static void list_status(char *v, uint32_t max)
{
    if (!stick_ready()) {
        ax_cpy(v, set.usb_pc == USB_COMPUTER ? "COMPUTER IN, THROUGH THE ISO"
                 : set.usb_pc == USB_CARD ? "CARD IN, THROUGH THE ISO" : "PLUG THE USB STICK", max);
    } else if (bl_busy) {
        ax_cpy(v, "PLAYING...", max);
    } else if (bl_err) {
        ax_cpy(v, "READ ERROR", max);
    } else if (!bl_n) {
        ax_cpy(v, bl_more ? "TOO MANY ITEMS" : "EMPTY", max);
    } else {
        ax_int(v, (int32_t)bl_n);
        ax_cat(v, bl_more ? "+ ITEMS" : " ITEMS", max);
    }
}

static void list_strip(uint32_t s)
{
    char t[AX_NAME + 8], v[40];
    uint16_t n = list_lines(), k;
    if (s == 0) {
        header("LIST", stick_text(), stk_state == STK_READY && !set.usb_pc ? C_AMB : C_DIM);
        fit(t, bl_path, 228, &FONT_S);
        cv_text(6, 36, &FONT_S, t, C_AMB);
        list_status(v, sizeof v);
        cv_text(6, 55, &FONT_XS, v, C_GRAY);
        return;
    }
    for (k = 0; k < 4u; k++) {
        uint16_t line = (uint16_t)(ui.top + (s - 1u) * 4u + k);
        int32_t y = (int32_t)k * 20;
        int sel = line == ui.sel;
        if (line >= n)
            break;
        if (sel)
            cv_rect(0, y, 240, 19, C_LINE);
        if (list_is_up(line)) {
            cv_text(6, y + 2, &FONT_S, ">", C_AMB);
            ax_cpy(v, "..", sizeof v);
        } else {
            uint16_t i = list_at(line);
            if (bl_kind(i) == BL_DIR)
                cv_text(6, y + 2, &FONT_S, ">", C_AMB);
            fit(v, bl_name(i), 200, &FONT_S);
        }
        cv_text(20, y + 2, &FONT_S, v, sel ? C_WHITE : C_GRAY);
    }
    if (s == 2 && n)
        cv_text(6, 63, &FONT_XS, set.automix ? "SEL OPENS, SAVE PLAYS" : "SEL OPENS, SAVE LOADS A/B", C_GRAY);
}

static void set_strip(uint32_t s)
{
    char v[24];
    uint32_t k;
    if (s == 0) {
        header("SETTINGS", set_dirty ? "EDITED" : "", set_dirty ? C_HI : C_DIM);
        cv_text(6, 34, &FONT_XS, "SELECT PICKS THE LINE", C_GRAY);
        cv_text(6, 50, &FONT_XS, "ALGO AND PRESET CHANGE", C_GRAY);
        cv_text(6, 65, &FONT_XS, set_dirty ? "SAVE KEEPS SETTINGS" : "HOME FERME", set_dirty ? C_HI : C_GRAY);
        return;
    }
    for (k = 0; k < 4u; k++) {
        uint8_t r = (uint8_t)(ui.stop + (s - 1u) * 4u + k);
        int32_t y = (int32_t)k * 20;
        if (r >= N_SROW)
            break;
        if (r == ui.srow)
            cv_rect(0, y, 240, 19, C_LINE);
        cv_text(6, y + 2, &FONT_S, SROW_NAME[r], r == ui.srow ? C_WHITE : C_GRAY);
        srow_value(r, v, sizeof v);
        cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, C_HI);
    }
}

/* the dub siren's module, its two pages (the LFO button walks them, the third press leaves it): the
 * header, then the page's knobs, the rows split over the two lower strips */
static void siren_strip(uint32_t s)
{
    char v[24];
    uint32_t k, base, n, half, off;
    if (s == 0) {
        header("DUB SIREN", siren_on() ? "ON" : "OFF", siren_on() ? C_HI : C_DIM);
        if (siren_page() == 0) {
            cv_text(6, 18, &FONT_XS, "PAGE 1/2 PRESETS", C_GRAY);
            cv_text(6, 34, &FONT_XS, "K1 PRESET, K2 WAVE, K3 PITCH", C_GRAY);
            cv_text(6, 50, &FONT_XS, "K4 ECHO, SHIFT+K4 REVERB", C_GRAY);
            cv_text(6, 65, &FONT_XS, "KEYS = PADS, LFO NEXT, P PRESET", C_GRAY);
        } else {
            cv_text(6, 18, &FONT_XS, "PAGE 2/2 MODULATION", C_GRAY);
            cv_text(6, 34, &FONT_XS, "K1 SWEEP, K2 SPEED, K3 LFO", C_GRAY);
            cv_text(6, 50, &FONT_XS, "SHIFT+K3 GLIDE, K4 SYNC", C_GRAY);
            cv_text(6, 65, &FONT_XS, "SHIFT+K4 LEVEL, LFO LEAVES, A SPEED", C_GRAY);
        }
        return;
    }
    base = (uint32_t)siren_page() * 5u;
    n = siren_page() ? 6u : 5u;                /* the second page carries the glide, six rows */
    half = (n + 1u) / 2u;                      /* the page's rows, the half on each strip */
    off = s == 1u ? 0u : half;
    for (k = 0; k < half && off + k < n; k++) {
        uint8_t r = (uint8_t)(base + off + k);
        int32_t y = (int32_t)k * 20;
        cv_text(6, y + 2, &FONT_S, siren_row(r), C_WHITE);
        siren_value(r, v, sizeof v);
        cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, C_HI);
    }
}

/* the echo module's page (the FX button): its three knobs, and what the tail does */
static void echo_strip(uint32_t s)
{
    char v[24];
    uint32_t k;
    if (s == 0) {
        header("ECHO", siren_on() ? "SIREN ON" : "SIREN OFF", siren_on() ? C_HI : C_DIM);
        cv_text(6, 34, &FONT_XS, "K1 FEEDBACK, K2 TIME, K3 TONE", C_GRAY);
        cv_text(6, 50, &FONT_XS, "K4 DRIVE, SHIFT+K2 WOW, SHIFT+K4 MODE", C_GRAY);
        cv_text(6, 65, &FONT_XS, "SHIFT+FX LEAVES, LFO = SIREN", C_GRAY);
        return;
    }
    for (k = 0; k < 4u; k++) {
        uint8_t r = (uint8_t)((s - 1u) * 4u + k);
        int32_t y = (int32_t)k * 20;
        if (r >= NECH)
            break;
        cv_text(6, y + 2, &FONT_S, echo_row(r), C_WHITE);
        echo_value(r, v, sizeof v);
        cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, C_HI);
    }
}

/* ------------------------------------------------------------ the ISO graph --- */

/* the graph's window, in dB, and its grid, DUBSTATION's: from -36 (the floor) to +24 (the top) */
#define KG_FLOOR (-36.0f)
#define KG_TOP 24.0f
#define KG_P 48                        /* the points of the curve, log-spaced 20 Hz .. 20 kHz */

static float kg_band[4][KG_P] PLAT_POOL;       /* the four bands' response, and their sum, redraw after redraw */
static float kg_tot[KG_P] PLAT_POOL;

/* where a frequency sits on the graph's x: log from 20 Hz, three decades to 20 kHz */
static int32_t kg_x(float f, int32_t x0, float px)
{
    return x0 + (int32_t)(fm_log2f(f / 20.0f) * 0.30103f * (float)px * 0.33333333f);
}

/* the newest 256 frames of the players' bus, a Goertzel a point of the curve's grid, smoothed like an analyser's
 * display: what the curve draws its spectrum from */
static void spec_step(void)
{
    uint32_t end = spec.wr, i;
    if (end == spec.rd)
        return;                                /* nothing came since the last look */
    {
        uint32_t f = plat_lock(), j;
        for (j = 0; j < 256u; j++)
            spec.buf[j] = spec.ring[(end - 256u + j) & 511u];
        plat_unlock(f);
        spec.rd = end;
    }
    for (i = 0; i < KG_P; i++) {
        float f = 20.0f * fm_powf(1000.0f, (float)(int32_t)i / (float)(KG_P - 1));
        float w = 6.2831853f * f / (float)AX_HZ, coef = 2.0f * fm_cosf(w);
        float s1 = 0.0f, s2 = 0.0f, m, db;
        uint32_t j;
        for (j = 0; j < 256u; j++) {
            float s = spec.buf[j] + coef * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        m = fm_sqrtf(s1 * s1 + s2 * s2 - coef * s1 * s2) * (1.0f / 128.0f) + 1e-9f;
        db = 20.0f * fm_log2f(m) * 0.30103f + 12.0f;   /* dBFS, lifted so a level mix crosses the curve */
        spec.db[i] = spec.has ? spec.db[i] * 0.6f + db * 0.4f : db;
    }
    spec.has = 1;
}

/* the filter's curve and, under it, the sound that goes through: the same graph DUBSTATION draws, on a strip. The
 * four bands' curves sit dim (a cut band: hatched instead), the sum of the four bright, the spectrum beside them */
static void iso_graph(int32_t y0, int32_t h)
{
    float (*band)[KG_P] = kg_band;
    float *tot = kg_tot;
    float cen[ISO_BANDS], ed[3];
    uint8_t kill;
    int32_t py0 = y0 + 17, py1 = y0 + h - 4, x0 = 4, x1 = 235, k, i;
    float ph = py1 - py0, px = x1 - x0;
    spec_step();
    iso_centers_hz(cen);
    ed[0] = fm_sqrtf(cen[0] * cen[1]);
    ed[1] = fm_sqrtf(cen[1] * cen[2]);
    ed[2] = fm_sqrtf(cen[2] * cen[3]);
    {   /* the response, recomputed here: a redraw costs a few thousand float ops, the knobs turn a few a second */
        float fr[KG_P];
        for (k = 0; k < KG_P; k++)
            fr[k] = 20.0f * fm_powf(1000.0f, (float)k / (float)(KG_P - 1));
        iso_curve(fr, KG_P, band[0], ISO_BANDS, tot, &kill);
    }
    {   /* the grid: 0 dB dashed bright, the rest dotted; the decades, dotted */
        int32_t d, db;
        for (db = (int32_t)KG_TOP; db >= (int32_t)KG_FLOOR; db -= 12) {
            int32_t y = py0 + (int32_t)((KG_TOP - (float)db) / (KG_TOP - KG_FLOOR) * ph);
            if (db == 0) {
                for (d = x0; d <= x1; d += 4)
                    cv_pset(d, y, C_LINE);
            } else {
                for (d = x0; d <= x1; d += 3)
                    cv_pset(d, y, C_DIM);
            }
        }
        for (k = 1; k <= 3; k++) {
            int32_t x = kg_x(100.0f * (float)k, x0, px);
            for (d = py0; d <= py1; d += 3)
                cv_pset(x, d, C_DIM);
        }
    }
    for (i = 0; i < ISO_BANDS; i++) {          /* a cut band: its region, hatched */
        float rl = i ? ed[i - 1] : 20.0f, rr = i < 3 ? ed[i] : 20000.0f;
        if (kill >> i & 1u) {
            int32_t xa = kg_x(rl, x0, px), xb = kg_x(rr, x0, px), x;
            for (x = xa - (py1 - py0); x < xb; x += 9) {
                int32_t xa2 = x < xa ? xa : x, xb2 = x + (py1 - py0) > xb ? xb : x + (py1 - py0);
                if (xb2 > xa2)
                    cv_line(xa2, py1, xb2, py1 - (xb2 - xa2), C_DIM);
            }
        }
    }
    if (spec.has) {                            /* the spectrum, under the curves (DUBSTATION draws it pale) */
        int32_t first = 1, lx = 0, ly = 0;
        for (k = 0; k < KG_P; k++) {
            int32_t x = x0 + k * px / (KG_P - 1);
            int32_t y = py0 + (int32_t)((KG_TOP - fm_clampf(spec.db[k], KG_FLOOR, KG_TOP)) /
                                        (KG_TOP - KG_FLOOR) * ph);
            if (first) {
                lx = x;
                ly = y;
                first = 0;
                continue;
            }
            cv_line(lx, ly, x, y, C_AMB);
            lx = x;
            ly = y;
        }
    }
    for (i = 0; i < ISO_BANDS; i++) {          /* the bands' curves, the live ones */
        int32_t first = 1, lx = 0, ly = 0;
        if (kill >> i & 1u)
            continue;
        for (k = 0; k < KG_P; k++) {
            int32_t x = x0 + k * px / (KG_P - 1);
            int32_t y = py0 + (int32_t)((KG_TOP - fm_clampf(band[i][k], KG_FLOOR, KG_TOP)) /
                                        (KG_TOP - KG_FLOOR) * ph);
            if (first) {
                lx = x;
                ly = y;
                first = 0;
                continue;
            }
            cv_line(lx, ly, x, y, C_GRAY);
            lx = x;
            ly = y;
        }
    }
    {                                          /* the sum of the four, bright, double-struck for weight */
        int32_t k2, pass;
        for (pass = 0; pass < 2; pass++)
            for (k2 = 0; k2 + 1 < KG_P; k2++) {
                int32_t xa = x0 + k2 * px / (KG_P - 1), xb = x0 + (k2 + 1) * px / (KG_P - 1);
                int32_t ya = py0 + (int32_t)((KG_TOP - fm_clampf(tot[k2], KG_FLOOR, KG_TOP)) /
                                             (KG_TOP - KG_FLOOR) * ph);
                int32_t yb = py0 + (int32_t)((KG_TOP - fm_clampf(tot[k2 + 1], KG_FLOOR, KG_TOP)) /
                                             (KG_TOP - KG_FLOOR) * ph);
                cv_line(xa, ya + pass, xb, yb + pass, C_HI);
            }
    }
    {                                          /* the edges, dashed, and the bands' names */
        for (i = 0; i < 3; i++) {
            int32_t x = kg_x(ed[i], x0, px), y;
            for (y = py0; y <= py1; y += 4) {
                cv_pset(x, y, C_GRAY);
                cv_pset(x, y + 1, C_GRAY);
            }
        }
        for (i = 0; i < ISO_BANDS; i++) {
            float rl = i ? ed[i - 1] : 20.0f, rr = i < 3 ? ed[i] : 20000.0f;
            int32_t xa = kg_x(rl, x0, px), xb = kg_x(rr, x0, px);
            cv_text((xa + xb - (int32_t)text_w(&FONT_XS, ISO_NAME[i])) / 2, y0 + 1, &FONT_XS, ISO_NAME[i],
                    kill >> i & 1u ? C_AMB : C_GRAY);
        }
    }
}

/* one of the ISO's pages (GLO): the header and the hints, the four bands' rows, and the graph */
static void iso_strip(uint32_t s)
{
    int pg = pg_iso(ui.page);
    char v[24];
    uint32_t k;
    if (s == 0) {
        header(iso_page_name(pg), "ISO", C_HI);
        cv_text(6, 34, &FONT_XS, "K1 SUB, K2 BASS, K3 MID, K4 TOP", C_GRAY);
        cv_text(6, 50, &FONT_XS, "GLO NEXT PAGE, SHIFT+GLO LEAVES", C_GRAY);
        cv_text(6, 65, &FONT_XS, "THE 4 WHITE KEYS CUT", C_GRAY);
        return;
    }
    if (s == 1) {
        for (k = 0; k < ISO_BANDS; k++) {
            int32_t y = (int32_t)k * 20;
            uint8_t cut = iso_killed(k);
            cv_text(6, y + 2, &FONT_S, iso_band_name(k), cut ? C_AMB : C_WHITE);
            iso_value(pg, k, v, sizeof v);
            cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, cut ? C_DIM : C_HI);
        }
        return;
    }
    iso_graph(0, (int32_t)STRIP_H);
}

/* the reverb's page (the ENV button): its six knobs over two strips, and the graph under the last row */
static void rev_strip(uint32_t s)
{
    char v[24];
    uint32_t k;
    if (s == 0) {
        header("REVERB", rev_wet_x100() ? "ON" : "OFF", rev_wet_x100() ? C_HI : C_DIM);
        cv_text(6, 34, &FONT_XS, "K1 ROOM, K2 DAMPING, K3 CUTOFF", C_GRAY);
        cv_text(6, 50, &FONT_XS, "SHIFT+K1 TYPE, K4 RESO, SHIFT+K2 DW", C_GRAY);
        cv_text(6, 65, &FONT_XS, "SHIFT+ENV LEAVES, LFO = SIREN", C_GRAY);
        return;
    }
    if (s == 1) {
        for (k = 0; k < 4u; k++) {
            int32_t y = (int32_t)k * 20;
            cv_text(6, y + 2, &FONT_S, rev_row((int)k), C_WHITE);
            rev_value((int)k, v, sizeof v);
            cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, C_HI);
        }
        return;
    }
    cv_text(6, 2, &FONT_S, rev_row(REV_DW), C_WHITE);
    rev_value(REV_DW, v, sizeof v);
    cv_text(234 - text_w(&FONT_S, v), 2, &FONT_S, v, C_HI);
    cv_text(6, 22, &FONT_S, rev_row(REV_TYPE), C_WHITE);
    rev_value(REV_TYPE, v, sizeof v);
    cv_text(234 - text_w(&FONT_S, v), 22, &FONT_S, v, C_HI);
    iso_graph(42, (int32_t)STRIP_H - 42);
}

/* the meter's bar from a per-mille of full scale: a log scale, -48 dB at the left end and 0 dB at the right */
static int32_t pc_bar(int32_t x1000)
{
    float v = (float)x1000 * 0.001f;
    float db = 20.0f * fm_logf(v > 1e-6f ? v : 1e-6f) * (1.0f / 2.3025851f);
    int32_t f = (int32_t)((db + 48.0f) * 4.375f + 0.5f);            /* 210 px of scale */
    return f < 0 ? 0 : (f > 210 ? 210 : f);
}

/* the channel's level: two bars, a channel each, the peak as a tick ahead of the bar. The header's right is the
 * COMPUTER row's attenuation — the fixed one, the knob's travel being the channel's own volume */
static void pc_vu_strip(void)
{
    char v[24];
    uint32_t ch;
    ax_cpy(v, PC_ATT_NAME[set.pc_att], sizeof v);
    header("LEVEL", v, set.pc_att == 9u ? C_DIM : C_GRAY);
    for (ch = 0; ch < 2u; ch++) {
        int32_t y = (int32_t)ch * 30 + 30;      /* below the header's line: at 6 the first bar sat on the
                                                 * LEVEL words and their value (the user's overlap, 1.3.0) */
        int32_t w = pc_bar(pc_lvl((int)ch)), p = pc_bar(pc_peak((int)ch));
        cv_text(6, y, &FONT_S, ch ? "R" : "L", C_WHITE);
        cv_rect(24, y + 6, 210, 9, C_LINE);
        cv_rect(24, y + 6, w, 9, C_WHITE);
        if (p > 5)
            cv_rect(24 + p - 5, y + 6, 4, 9, C_AMB);
    }
}

/* the channel's four knobs, the duties HOME's K1..K4 carry while the port is the computer's: each its name, its
 * bar (the volume from the left; the shelves and the filter from the middle, cuts and the low pass to the left)
 * and its value */
static void pc_tone_strip(void)
{
    static const char *const ROW[4] = { "VOL", "LOW", "HIGH", "FILTER" };
    char v[24];
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        int32_t y = (int32_t)k * 20;
        int32_t w = 0, mid = 0;
        if (k == 0) {
            ax_int(v, ui.pc_fader);
            w = (int32_t)ui.pc_fader * 122 / 100;
        } else if (k == 3) {
            int32_t n;
            if (!ui.pc_filt) {
                ax_cpy(v, "OFF", sizeof v);
            } else {
                n = ui.pc_filt < 0 ? -(int32_t)ui.pc_filt : (int32_t)ui.pc_filt;
                ax_int(v, n);
                ax_cat(v, ui.pc_filt < 0 ? " LOW" : " HIGH", sizeof v);
                w = (n * 61 + 8) / 16;
                mid = ui.pc_filt < 0 ? -w : w;
            }
        } else {
            int8_t n = k == 1 ? ui.pc_lo : ui.pc_hi;
            ax_int(v, n);
            ax_cat(v, " DB", sizeof v);
            w = ((n < 0 ? -(int32_t)n : (int32_t)n) * 61 + 6) / 12;
            mid = n < 0 ? -w : w;
        }
        cv_text(6, y + 2, &FONT_S, ROW[k], C_WHITE);
        cv_rect(64, y + 6, 122, 8, C_LINE);
        if (k == 0)
            cv_rect(64, y + 6, w, 8, C_WHITE);         /* the volume, from the left */
        else if (mid < 0)
            cv_rect(64 + 61 - w, y + 6, w, 8, C_WHITE);    /* a cut, or the low pass: left of the middle */
        else if (w)
            cv_rect(64 + 61, y + 6, w, 8, C_WHITE);        /* a boost, or the high pass: right of the middle */
        cv_text(234 - text_w(&FONT_S, v), y + 2, &FONT_S, v, C_HI);
    }
}

static void strip(uint32_t s)
{
    cv_begin(240, STRIP_H, C_BLACK);
    if (ui.page == PG_LIST)
        list_strip(s);
    else if (ui.page == PG_SET)
        set_strip(s);
    else if (ui.page == PG_SIREN)
        siren_strip(s);
    else if (ui.page == PG_ECHO)
        echo_strip(s);
    else if (ui.page == PG_REV)
        rev_strip(s);
    else if (pg_iso(ui.page) >= 0)
        iso_strip(s);
    else if (s == 1u) {
        if (ui.page == PG_DECKS && set.usb_pc)     /* the decks are silent: the channel's meter */
            pc_vu_strip();
        else
            decks_mid();
    } else if (s == 2u) {
        if (ui.page == PG_DECKS && set.usb_pc)     /* ... and its knobs' bars */
            pc_tone_strip();
        else
            deck_gfx();
    }
    else
        decks_head();
    cv_blit(0, STRIP_H * s);
}

void app_ui_init(void)
{
    ui.fader[0] = ui.fader[1] = 100;
    ui.pc_fader = 100;
    ui.dirty = 7u;
    lcd_fill(0, 0, 240, 240, C_BLACK);
}

void app_frame(void)
{
    uint32_t now = plat_ms(), s;
    AX_TICK(6, input());
#ifdef PLAT_HOST
    { long _a = ax_now();
#endif
    speak();
    if (ui.msg_until && now >= ui.msg_until) {      /* the message is gone: the header is the page's again */
        ui.msg_until = 0;
        ui.dirty |= 1u;
    }
    if (am_over != ui.was_over) {
        ui.was_over = am_over;
        ui.dirty = 7u;
        if (am_over)
            app_say("PLAYLIST", "DONE");
    }
    if (ui.page == PG_DECKS && now - ui.drawn >= 500u)
        ui.dirty = 7u;                              /* the decks: their times, where they are */
    if (ui.page == PG_DECKS && now - ui.drawn >= 120u)
        ui.dirty |= 4u;                             /* the players' meter falls, whichever side the port is on */
    if ((pg_iso(ui.page) >= 0 || ui.page == PG_REV) && now - ui.drawn >= 160u)
        ui.dirty |= 4u;                             /* the ISO graph: the spectrum moves, the curve follows the knobs */
    if (!ui.dirty)
        return;
    for (s = 0; s < 3u; s++)
        if (ui.dirty & (1u << s))
            strip(s);
    ui.dirty = 0;
    ui.drawn = now;
#ifdef PLAT_HOST
    ax_tus[7] += ax_now() - _a;
    }
#endif
}

/* ---------------------------------------------------------------- the render --- */

/* above 0.8 of full scale the wave is bent back (a soft top: two tracks at once do not crackle), and never past it */
static inline float ax_shape(float x)
{
    float a = fm_fabsf(x);
    if (a < 0.8f)
        return x;
    a = 0.8f + 0.2f * fm_tanhf((a - 0.8f) * 5.0f);
    return x < 0.0f ? -a : a;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, of;
    float gain = (float)master_q12 / 4096.0f, pg;   /* the MASTER's gain, 0..1 (read once a block): the mix and the
                                                     * shaper live at +-1.0, and the output's 24-bit scale is applied
                                                     * once, after the shaper */
    uint8_t hold = am_hold, split = set.split;
    const float *cue;
    if (n > APP_BLOCK)
        n = APP_BLOCK;
    of = ax_of;
    memset(ax_mix, 0, sizeof ax_mix);
    memset(ax_cue, 0, sizeof ax_cue);
    if (!hold || ax_pg > 0.0f) {                    /* paused: the clock stops with the sound */
        if (dk[0].on && dk[0].t0 != NEVER) {
            if (dk[0].rew)
                deck_rew_block(&dk[0], dk_revr[0], ax_mix, ax_cue, n, of);
            else if (dk[0].paused)
                dk[0].t0 += n;                      /* held by hand: its clock holds, its sound with it */
            else
                deck_block(&dk[0], dk_ring[0], (int32_t)(of - dk[0].t0), ax_mix, ax_cue, n);
        }
        if (dk[1].on && dk[1].t0 != NEVER) {
            if (dk[1].rew)
                deck_rew_block(&dk[1], dk_revr[1], ax_mix, ax_cue, n, of);
            else if (dk[1].paused)
                dk[1].t0 += n;
            else
                deck_block(&dk[1], dk_ring[1], (int32_t)(of - dk[1].t0), ax_mix, ax_cue, n);
        }
        ax_of = of + n;
    }
#ifdef APP_USB_ROUTE
    {   /* the computer's audio (the port in COMPUTER mode, fm1.toml usb_audio_out): through the computer's
         * channel — the fader, the LOW and the HIGH shelves, the DJ filter, HOME's four knobs while the port is
         * the computer's — into the players' bus before the ISO, the filter, then the siren and its returns,
         * land on it. The meter reads what the channel lets through. Silence while nothing comes (the stick's
         * mode, or the computer not playing) */
        const int32_t *in = plat_usb_audio_in();
        if (in)
            pc_block(in, ax_mix, n, PC_GAIN[set.pc_att] * (1.0f / 8388608.0f));   /* 24-bit as sent, the bus at +-1.0 */
    }
#endif
    if (!iso_neutral())                             /* the players' bus, before anything else joins it: the siren
                                                     * and the returns stay outside the kill switches, as in
                                                     * DUBSTATION */
        iso_render(ax_mix, n);
    {   /* what the ISO graph draws its spectrum from: the players after the filter (the screen's band comes later,
         * in the main loop — the ISR only keeps the bus coming) */
        uint32_t j;
        for (j = 0; j < n; j++)
            spec.ring[(spec.wr + j) & 511u] = (ax_mix[2u * j] + ax_mix[2u * j + 1u]) * 0.5f;
        spec.wr += n;
    }
    siren_render(ax_mix, ax_cue, n, hold);          /* the dub siren's voice, dry, and its two sends */
    {   /* the two momentary sends (the last two white keys, the scan published their state): while a key is down
         * the players' bus — the decks and the computer alike, after the ISO — feeds the FX, the dub mixer's
         * throw; released, the send is gone and the FX ring out (the tape's tail, the reverb's ROOM). Both
         * answered the siren alone first; the program joins at half the mono bus (the siren's whole voice is
         * 1.0, the same headroom), and the reverb hears nothing of the mix otherwise — the players' path stays
         * clean until the key asks for air */
        if (((ax_send_keys >> ECH_SEND_KEY & 1u) || dk[0].rew == 1u || dk[1].rew == 1u) && !hold) {
            echo_live = 1;                     /* the tape turns on the program's send, as on the siren's — and
                                                * while a deck pulls up, whatever the hand did to the send key:
                                                * the tape catches the spinback */
            for (i = 0; i < n; i++)
                echo_in[i] += (ax_mix[2u * i] + ax_mix[2u * i + 1u]) * 0.5f;
        }
        if ((ax_send_keys >> RVB_SEND_KEY & 1u) && !hold)
            for (i = 0; i < n; i++)
                sir_send[i] += (ax_mix[2u * i] + ax_mix[2u * i + 1u]) * 0.5f;
    }
    echo_render(ax_mix, ax_cue, n, hold);           /* the echo module's repeats, fed by the siren's send and the
                                                     * echo-send key */
    reverb_render(ax_mix, sir_send, n, hold);       /* the reverb's return, fed by the key's send and the siren's
                                                     * own alone; lands after everything, outside the ISO */
    pg = ax_pg + ((hold ? 0.0f : 1.0f) - ax_pg) * (1.0f / 256.0f);   /* ~30 ms either way: no click */
    if (hold && pg < 0.004f)
        pg = 0.0f;
    else if (!hold && pg > 0.996f)
        pg = 1.0f;
    ax_pg = pg;
    ax_gain += 0.25f * (gain - ax_gain);
    cue = (ui.cue[0] || ui.cue[1]) ? ax_cue : ax_mix;  /* no deck picked: the headphones have the mix */
    {   /* the master's meter: what the output makes, a channel each (the bar jumps to a block's peak and falls,
         * about a second of full travel) */
        float p0 = 0.0f, p1 = 0.0f;
        for (i = 0; i < n; i++) {
            float l = ax_mix[2u * i], r = ax_mix[2u * i + 1u];
            if (split) {                                /* SPLIT: the left is the master (mono), the right the headphones */
                l = (l + r) * 0.5f;
                r = (cue[2u * i] + cue[2u * i + 1u]) * 0.5f;
            }
            l = ax_shape(l * ax_gain * pg);
            r = ax_shape(r * ax_gain * pg);
            lr[2u * i] = (int32_t)(l * 8300000.0f);
            lr[2u * i + 1] = (int32_t)(r * 8300000.0f);
            l = fm_fabsf(l);
            if (l > p0)
                p0 = l;
            r = fm_fabsf(r);
            if (r > p1)
                p1 = r;
        }
        for (i = 0; i < 2u; i++) {
            int32_t v = mx_pk[i], b = (int32_t)((i ? p1 : p0) * 1000.0f + 0.5f);
            mx_pk[i] = b > v ? b : (v > 6 ? v - 6 : 0);
        }
    }
}

void app_panic(void)
{
    am_hold = 1;
    ax_pg = 0.0f;
    deck_halt(&dk[0]);
    deck_halt(&dk[1]);
}

/* ------------------------------------------------------------ the simulator --- */
#ifdef PLAT_HOST
void ax_stall_us(uint32_t us) { host_stall_us += us; }
#include "host/stick_host.c"

static int deck_expect(int di, const char *what, int *got)
{
    const deck_t *d = &dk[di];
    if (!strcmp(what, "state"))
        *got = d->state;
    else if (!strcmp(what, "starve"))
        *got = (int)d->starve;
    else if (!strcmp(what, "sync"))
        *got = am_synced[di] && d->synced;
    else if (!strcmp(what, "paused"))
        *got = d->paused && d->on;
    else if (!strcmp(what, "rew"))
        *got = d->rew;
    else if (!strcmp(what, "cue"))
        *got = d->cue_on;
    else if (!strcmp(what, "cueat"))
        *got = (int)d->cue_ft;
    else if (!strcmp(what, "bpm"))
        *got = d->an.bpm10;
    else if (!strcmp(what, "rate"))
        *got = (int)(d->rate * 10000.0f + 0.5f);
    else if (!strcmp(what, "pos"))
        *got = d->state == DK_PLAYING ? (int)(d->ft_start + d->rate * (float)(int32_t)(ax_of - d->t0)) : -1;
    else if (!strcmp(what, "an"))
        *got = d->an.state;
    else if (!strcmp(what, "grid"))
        *got = d->an.has_grid;
    else if (!strcmp(what, "cueft"))
        *got = (int)d->an.cue;
    else if (!strcmp(what, "outend"))
        *got = d->an.out_end;
    else if (!strcmp(what, "total"))
        *got = d->an.total_ft ? (int)d->an.total_ft : (int)d->info.est_frames;
    else if (!strcmp(what, "track"))
        *got = d->track == 0xFFFFu ? 0 : (int)d->track + 1;
    else if (!strcmp(what, "strong"))
        *got = d->an.n_strong;
    else if (!strcmp(what, "fade"))
        *got = (int)(deck_fade((int32_t)(ax_of - d->t0), d->fh_a, d->fh_b, d->fh_0, d->fh_1, d->fade_pow) * 1000.0f + 0.5f);
    else if (!strcmp(what, "role"))
        *got = am_role[di];
    else
        return 0;
    return 1;
}

int app_expect(const char *what, int *got)
{
    size_t n = strlen(what);
    char nm[16];
    if (n > 1 && n - 1u < sizeof nm && (what[n - 1] == 'A' || what[n - 1] == 'B')) {
        memcpy(nm, what, n - 1u);                  /* the deck's name without its suffix */
        nm[n - 1u] = 0;
        if (deck_expect(what[n - 1] == 'A' ? 0 : 1, nm, got))
            return 1;
    }
    if (!strcmp(what, "track"))
        *got = am_cur < 0 ? 0 : am_cur + 1;
    else if (!strcmp(what, "transitions"))
        *got = (int)am_count;
    else if (!strcmp(what, "playing"))
        *got = am_open && !am_over;
    else if (!strcmp(what, "open"))
        *got = am_open;
    else if (!strcmp(what, "over"))
        *got = am_over;
    else if (!strcmp(what, "planned"))
        *got = am_planned;
    else if (!strcmp(what, "gridded"))
        *got = am_gridded;
    else if (!strcmp(what, "hold"))
        *got = am_hold;
    else if (!strcmp(what, "master"))
        *got = am_master_set ? (int)(am_master * 10.0f + 0.5f) : 0;
    else if (!strcmp(what, "of"))
        *got = (int)ax_of;
    else if (!strcmp(what, "t0"))
        *got = am_planned ? (int)am_t0 : -1;
    else if (!strcmp(what, "t1"))
        *got = am_planned ? (int)am_t1 : -1;
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "sel"))
        *got = ui.sel;
    else if (!strcmp(what, "lines"))
        *got = list_lines();
    else if (!strcmp(what, "pln"))
        *got = pl_n;
    else if (!strcmp(what, "plist"))
        *got = pl_on;
    else if (!strcmp(what, "stk"))
        *got = stk_state;
    else if (!strcmp(what, "reads"))
        *got = (int)(stk_reads > 0x7FFFFFFFu ? 0x7FFFFFFFu : stk_reads);
    else if (!strcmp(what, "busy"))
        *got = pl_busy || bl_busy;
    else if (!strcmp(what, "pbpm"))
        *got = am_play_bpm10();                        /* the tempo the room hears: the lead deck's own
                                                        * beats at the rate it plays them */
    else if (!strcmp(what, "siren"))
        *got = siren_on();
    else if (!strcmp(what, "sirpg"))
        *got = ui.page == PG_SIREN ? siren_page() + 1 : 0;    /* 0 off the module, 1..3 its page */
    else if (!strcmp(what, "sirpre"))
        *got = siren_pre();
    else if (!strcmp(what, "sirwav"))
        *got = siren_wav();
    else if (!strcmp(what, "sirton"))
        *got = siren_ton();
    else if (!strcmp(what, "sires"))
        *got = siren_esnd();
    else if (!strcmp(what, "sirswp"))
        *got = siren_swp();
    else if (!strcmp(what, "sirspd"))
        *got = siren_spd_x10();
    else if (!strcmp(what, "sirlfw"))
        *got = siren_lfw();
    else if (!strcmp(what, "sirsyn"))
        *got = siren_syn();
    else if (!strcmp(what, "echpg"))
        *got = ui.page == PG_ECHO;
    else if (!strcmp(what, "echfb"))
        *got = echo_feedback();
    else if (!strcmp(what, "echsyn"))
        *got = echo_sync();
    else if (!strcmp(what, "echtm"))
        *got = echo_time_ms();
    else if (!strcmp(what, "ehton"))
        *got = echo_tone();
    else if (!strcmp(what, "echsat"))
        *got = echo_sat_x10();
    else if (!strcmp(what, "echwow"))
        *got = echo_wow_x100();
    else if (!strcmp(what, "sirgn"))
        *got = siren_gain_db();
    else if (!strcmp(what, "sirrv"))
        *got = siren_revsend();
    else if (!strcmp(what, "sirgld"))
        *got = siren_gld();
    else if (!strcmp(what, "sirpad"))
        *got = siren_pad();
    else if (!strcmp(what, "echpp"))
        *got = echo_pp();
    else if (!strcmp(what, "revtyp"))
        *got = rev_type();
    else if (!strcmp(what, "revpg"))
        *got = ui.page == PG_REV;
    else if (!strcmp(what, "revdw"))
        *got = rev_wet_x100();
    else if (!strcmp(what, "revroom"))
        *got = rev_room_x100();
    else if (!strcmp(what, "isok"))
        *got = (int)iso_killbits();
    else if (!strcmp(what, "isoneu"))
        *got = iso_neutral();
    else if (!strcmp(what, "isopg"))
        *got = pg_iso(ui.page);
    else if (!strncmp(what, "iso", 3) && strlen(what) <= 5u) {
        /* the ISO's knobs, read back: "isov0".."isov3" (or without the band: band 0) for VOL (dB), FREQ (Hz),
         * RES (tenths), EQ (dB) */
        int b = 0, page, ok = 1;
        switch (what[3]) {
        case 'v': page = ISO_V; break;
        case 'f': page = ISO_F; break;
        case 'q': page = ISO_Q; break;
        case 'e': page = ISO_E; break;
        default: ok = 0; page = 0; break;
        }
        if (ok && strlen(what) == 5u) {
            b = what[4] - '0';
            if (b < 0 || b >= (int)ISO_BANDS)
                ok = 0;
        }
        if (ok) {
            if (page == ISO_V)
                *got = iso.v[b] <= -59.0f ? -99 : (int)(iso.v[b] >= 0.0f ? iso.v[b] + 0.5f : iso.v[b] - 0.5f);
            else if (page == ISO_F)
                *got = (int)(iso.c[b] + 0.5f);
            else if (page == ISO_Q)
                *got = (int)(iso.q[b] * 10.0f + 0.5f);
            else
                *got = (int)(iso.e[b] >= 0.0f ? iso.e[b] + 0.5f : iso.e[b] - 0.5f);
            return 1;
        }
        return 0;
    } else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strcmp(what, "fader"))
        *got = dk[0].vol * 1000.0f + 0.5f;
    else if (!strcmp(what, "hpA"))
        *got = ui.cue[0];
    else if (!strcmp(what, "hpB"))
        *got = ui.cue[1];
    else if (!strcmp(what, "split"))
        *got = set.split;
    else if (!strcmp(what, "automix"))
        *got = set.automix;
    else if (!strcmp(what, "repeat"))
        *got = set.repeat;
    else if (!strcmp(what, "keylock"))
        *got = set.keylock;
    else if (!strcmp(what, "srow"))
        *got = ui.page == PG_SET ? ui.srow : -1;          /* the settings' cursor row, -1 off the page */
    else if (!strcmp(what, "usbpc"))
        *got = set.usb_pc;
    else if (!strncmp(what, "keylit.", 7)) {
        uint32_t key = (uint32_t)atoi(what + 7);       /* a key's LED at the last scan (input's ui.ledk) */
        *got = key < 32u ? (int)(ui.ledk >> key & 1u) : 0;
        return 1;
    } else if (!strcmp(what, "pcatt"))
        *got = set.pc_att;
    else if (!strcmp(what, "pcfader"))
        *got = ui.pc_fader;
    else if (!strcmp(what, "pclo"))
        *got = ui.pc_lo;
    else if (!strcmp(what, "pchi"))
        *got = ui.pc_hi;
    else if (!strcmp(what, "pcfilt"))
        *got = ui.pc_filt;
    else
        return 0;
    return 1;
}

int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)c;
    (void)d;
    if (!strcmp(cmd, "stick")) {                   /* stick FILE (a disk image, as the stick) or stick out */
        if (!strcmp(a, "out"))
            sh_close();
        else
            return sh_open(a);
        return 1;
    }
    if (!strcmp(cmd, "set")) {                     /* set NAME N: a setting, as the settings page would */
        int v = atoi(b);
        if (!strcmp(a, "automix"))
            set.automix = (uint8_t)(v != 0);
        else if (!strcmp(a, "keylock"))
            set.keylock = (uint8_t)(v != 0);
        else if (!strcmp(a, "mix_len"))
            set.mix_len = (uint8_t)v;
        else if (!strcmp(a, "max_tempo"))
            set.max_tempo = (uint8_t)v;
        else if (!strcmp(a, "fade_law"))
            set.fade_law = (uint8_t)(v != 0);
        else if (!strcmp(a, "bass_swap"))
            set.bass_swap = (uint8_t)(v != 0);
        else if (!strcmp(a, "split"))
            set.split = (uint8_t)(v != 0);
        else if (!strcmp(a, "repeat"))
            set.repeat = (uint8_t)(v != 0);
        else if (!strcmp(a, "tempo_auto"))
            set.tempo_auto = (uint8_t)(v != 0);
        else if (!strcmp(a, "bpm10"))
            set.bpm10 = (int16_t)v;
        else if (!strcmp(a, "usb_pc"))
            usb_set(v != 0);
        else if (!strcmp(a, "pc_att"))
            set.pc_att = (uint8_t)clamp(v, 0, 9);
        else
            return 0;
        return 1;
    }
    return 0;
}
#endif
