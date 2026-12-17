/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the small things every part shares: text (the FM-1's libc has memset, memcpy and memcmp), the
 * compiler barrier the platform's rings use, and numbers in the device's domains.
 *
 * Device time is counted in output frames since the start (44.1 kHz): it wraps every 27 hours, so times are
 * compared as differences, (int32_t)(a - b), never as absolutes. A deck's file time is counted in frames of the
 * file's own sample rate, from its first MPEG frame (both the player and the analysis count the same frames). */
#pragma once
#include <stdint.h>
#include "fastmath.h"

#ifndef RING_PUBLISH
#define RING_PUBLISH() ((void)0)              /* the host: plain calls, nothing to keep in order */
#endif

#ifdef PLAT_HOST
/* the simulator counts no time for a computation: what the device's main loop spends a while on (a decoded frame,
 * an analysis) is declared here, and the simulator's clock waits that long after the pass (host/plat_host.c) */
void ax_stall_us(uint32_t us);
#define AX_STALL(us) ax_stall_us(us)
#else
#define AX_STALL(us) ((void)0)
#endif

#define AX_HZ 44100u

/* ---- text: every buffer is bounded; a name is at most AX_NAME bytes, the screen shows fewer ---- */
#define AX_NAME 33u

static inline uint32_t ax_len(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static inline void ax_cpy(char *d, const char *s, uint32_t max)
{
    uint32_t i = 0;
    while (s[i] && i + 1u < max) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

static inline void ax_cat(char *d, const char *s, uint32_t max)
{
    uint32_t n = ax_len(d);
    if (n + 1u < max)
        ax_cpy(d + n, s, max - n);
}

static inline int ax_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static inline int ax_ieq(const char *a, const char *b)
{
    while (*a && ax_lower((unsigned char)*a) == ax_lower((unsigned char)*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

/* does s end with suffix, without regard to case (".mp3") */
static inline int ax_ends(const char *s, const char *suffix)
{
    uint32_t ls = ax_len(s), lx = ax_len(suffix);
    return ls >= lx && ax_ieq(s + ls - lx, suffix);
}

static inline void ax_int(char *b, int32_t v)
{
    char t[12];
    uint32_t u = v < 0 ? (uint32_t)(-v) : (uint32_t)v;
    int n = 0;
    do {
        t[n++] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

/* v10 in tenths: 1260 -> "126.0", -15 -> "-1.5" */
static inline void ax_fix1(char *b, int32_t v10)
{
    ax_int(b, v10 / 10);
    while (*b)
        b++;
    *b++ = '.';
    *b++ = (char)('0' + (v10 < 0 ? -v10 : v10) % 10u);
    *b = 0;
}

/* seconds as m:ss (h:mm:ss past an hour) */
static inline void ax_time(char *b, uint32_t sec)
{
    uint32_t h = sec / 3600u, m = (sec / 60u) % 60u, s = sec % 60u;
    if (h) {
        ax_int(b, (int32_t)h);
        while (*b)
            b++;
        *b++ = ':';
    }
    *b++ = (char)('0' + m / 10u);
    *b++ = (char)('0' + m % 10u);
    *b++ = ':';
    *b++ = (char)('0' + s / 10u);
    *b++ = (char)('0' + s % 10u);
    *b = 0;
}

/* the file name without its extension, in place-safe fashion: "A - B.MP3" -> "A - B" */
static inline void ax_stem(char *dst, const char *name, uint32_t max)
{
    uint32_t n = ax_len(name), k = n;
    while (k && name[k - 1u] != '.' && name[k - 1u] != '/')
        k--;
    if (k && name[k - 1u] == '.')        /* a dot, and none after a slash: an extension */
        n = k - 1u;
    if (!n)
        n = ax_len(name);
    if (n + 1u > max)
        n = max - 1u;
    for (k = 0; k < n; k++)
        dst[k] = name[k];
    dst[n] = 0;
}

/* the last path component */
static inline const char *ax_base(const char *path)
{
    const char *b = path;
    while (*path) {
        if (*path == '/' || *path == '\\')
            b = path + 1;
        path++;
    }
    return b;
}

/* a file name without a path or extension, for the screen */
static inline void ax_display(char *dst, const char *path, uint32_t max)
{
    ax_stem(dst, ax_base(path), max);
}

/* memmove: the staging buffers compact towards their start */
static inline void ax_move(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else if (d > s) {
        while (n--)
            d[n] = s[n];
    }
}

/* ---- numbers ---- */
static inline uint32_t ax_min_u32(uint32_t a, uint32_t b) { return a < b ? a : b; }
static inline float ax_minf(float a, float b) { return a < b ? a : b; }
static inline float ax_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* later (a >= b) in wrapping device time */
static inline int ax_after(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }
