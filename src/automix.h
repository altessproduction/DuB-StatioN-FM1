/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: what the engine's parts share. The engine is one compilation unit with the app: app.c includes these
 * files in order, after the platform's own, so what one part defines the next one sees. */
#pragma once
#include "ax.h"
#include "stick/fm1_stick.h"
#include "minimp3/minimp3.h"

/* ---------------------------------------------------------------- the settings --- */
#define SET_MAGIC 0x41554D31u          /* "AUM1": another magic in the store loads the defaults */
typedef struct {
    uint32_t magic;
    uint8_t automix;                   /* 1: each track is beat-matched into the next; 0: they follow with no gap */
    uint8_t mix_len;                   /* the transition's length, an index into MIX_BEATS */
    uint8_t keylock;                   /* 1: the tempo changes and the pitch stays (time stretch); 0: vinyl, both change */
    uint8_t max_tempo;                 /* how far a track may be re-timed, an index into MAX_TEMPO */
    uint8_t fade_law;                  /* 0: equal power (the loudness stays); 1: linear (the sum of the two stays) */
    uint8_t bass_swap;                 /* 1: the low bass changes hands in the middle of a transition */
    uint8_t split;                     /* 0: stereo; 1: the left is the master (mono) and the right the headphones */
    uint8_t repeat;                    /* 1: the playlist starts again at its end */
    uint8_t usb_pc;                    /* 1: the USB port stays a device, for a computer; 0 (the default): the stick's */
    uint8_t tempo_auto;                /* 1: the master tempo is the first track's; 0: the saved one */
    int16_t bpm10;                     /* the master tempo in tenths of a beat a minute, when it is not automatic */
    uint8_t pc_att;                    /* the computer's input (the port in COMPUTER mode), 0..9: its attenuation in steps of 3 dB,
                                          * 0 as sent (the default — and what an older save holds here), 9 muted */
    uint8_t rsv[1];
} settings_t;
static const uint16_t MIX_BEATS[] = {4, 8, 16, 32, 64};
static const uint8_t MAX_TEMPO[] = {4, 8, 16, 25};
#define N_MIX (sizeof MIX_BEATS / sizeof MIX_BEATS[0])
#define N_MAX_TEMPO (sizeof MAX_TEMPO / sizeof MAX_TEMPO[0])

/* ---------------------------------------------------------------- the MP3 file --- */
#define MP3_STAGE 4096u                /* bytes a stream keeps read ahead: eight sectors, more than the largest frame
                                        * (2881) and the header of the one after it (the pool's budget: 4608 did not fit) */
#define MP3_NEED  2886u                /* what a frame needs in the buffer: its bytes, and four for the next header */
#define MP3_SAMPLES 1152u              /* a layer III frame's samples a channel */

/* one stream over the stick: a staging buffer, where it is in the file, and FAT's hint for the next read */
typedef struct {
    uint32_t cluster, size;            /* the file, as its directory entry gives them */
    uint32_t end;                      /* the audio's last byte: an ID3v1 tag is left out */
    uint32_t off;                      /* the next byte of the file to read */
    uint32_t tag_end;                  /* where an ID3v2 tag ends (0: none): the audio starts there */
    fat_hint hint;
    uint8_t *buf;
    uint32_t len, pos;                 /* buf[0 .. len) is read; buf[pos .. len) is not decoded yet */
    uint8_t eof, err;
} mp3src_t;

typedef struct {
    char title[AX_NAME], artist[AX_NAME];   /* ID3v2's, empty when the file has none */
    uint16_t bpm10;                    /* ID3v2's TBPM, 0 when there is none */
    uint32_t est_frames;               /* the length the first frame announces (Xing), else one from the file's size */
    uint32_t hz;                       /* the first frame's sample rate */
    uint8_t stereo;
} mp3info_t;

typedef struct {
    uint32_t off;                      /* the frame's first byte in the file */
    uint16_t n;                        /* samples a channel: 1152, or 0 for a frame that would not decode */
    uint16_t hz;
    uint8_t ch, layer, kbps;           /* kbit/s, 320 at most */
} mp3frm_t;

/* open a file: its tags, its audio's first byte; 0, or -1 when the stick could not be read */
static int mp3_open(mp3src_t *s, uint32_t cluster, uint32_t size, uint8_t *buf, mp3info_t *info);
/* decode the next frame into pcm (1152 samples a channel); 1 = a frame, 0 = the end, -1 = a read error */
static int mp3_frame(mp3src_t *s, mp3dec_t *dec, mp3d_sample_t *pcm, mp3frm_t *f);

#define AM_MP3_US 200u                        /* what a decoded frame costs the device: the simulator's model (an
                                                * estimate, not a measure); the decks' budget and the pads' voices */

/* ---------------------------------------------------------------- the stick --- */
enum { STK_OFF, STK_LOOKING, STK_READY, STK_BAD };
static uint8_t stick_ready(void);

/* ---------------------------------------------------------------- the decks --- */
enum { DK_EMPTY, DK_LOADING, DK_READY, DK_ARMED, DK_PLAYING, DK_DONE };
#define RING_FRAMES 16384u            /* a deck's decoded audio: 64 KiB, 371 ms at 44.1 kHz. Was 32768 (743 ms):
                                        * the room went to the ISO filter and the reverb's lines. It still covers
                                        * most of what a stick's slowest read (500 ms) costs, and the decoder's
                                        * budget refills the ring within a few passes after any stall; a stall past
                                        * 371 ms now skips a deck where it did not before */
#define RING_MASK (RING_FRAMES - 1u)
#define WS_H 256u                     /* a time-stretch hop: 256 output frames */
#define WS_S 8u                       /* a hop's segment may start this many file frames either side of where it
                                        * should: enough for the sub-frame drift a hop can carry, and tight enough
                                        * that a flat correlation cannot drag a splice away from the beat (a wide
                                        * window here re-triggers transients: audible clicks) */
#define FPOS_STEP 256u                /* the analysis notes where every 256th MPEG frame starts: a player may start
                                        * from any of the file's first 64 (7 minutes), a few frames ahead of where it
                                        * should, decoding over them */
#define FPOS_N 64u

/* the pull-up (the black keys' Op3/Op8, new in 1.9.0 — they were the sync before): the deck's sound sweeps
 * backwards, faster to the end, the echo's send takes it, and after four seconds the deck is back at its top
 * and plays. The sweep is re-read from the file a chunk at a time: the producer decodes a chunk forward from
 * the analysis's nearest noted position and hands it over reversed, and the render reads the reversed stream
 * at the rising rate. The reversed stream lives in its own small ring; the deck's own ring keeps the forward
 * play, and the deck's own fields stay where the pause and the fades left them */
#define REW_SECS 4                     /* the pull-up's run, seconds */
#define REW_FRAMES (REW_SECS * AX_HZ)  /* its run, in output frames */
#define REW_SPIN 1.75f                 /* the rate at the end is 1 + this, in file frames an output frame */
#define REW_CHUNK 3u                   /* MPEG frames a chunk holds (3456 file frames, 78 ms): the sweep walks
                                        * down a chunk at a time, each from its nearest noted position */
#define REW_RING 4096u                 /* a deck's reversed stream: 8 KiB, 93 ms, the producer stays just ahead */
#define REW_MASK (REW_RING - 1u)
