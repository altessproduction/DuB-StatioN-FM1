/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the stick's folders and the playlists. A folder's listing (its folders, its .m3u files, its MP3s, each
 * sorted by name) is the browser's page. A playlist is either a folder (its MP3s, sorted, as the names run) or an
 * M3U file, whose lines are paths: relative to the file's folder, or from the stick's root, with either kind of
 * slash. The names on the stick are folded to ASCII by the FAT reader (an accented letter keeps its base); an M3U
 * line is UTF-8, or a Windows code page, and is folded the same way before it is compared.
 *
 * A listing and a playlist are read a step at a time from the main loop (bl_step, pl_step): the decks' rings hold
 * less than a second of sound, and a whole folder or a whole list read at once could cost more. Main loop only. */

enum { BL_DIR = 1, BL_LIST = 2, BL_MP3 = 3 };
#define BL_MAX 256u
#define BL_STEP 16u                      /* directory entries a pass reads (a sector holds sixteen) */

typedef struct {
    uint32_t cluster, size;
    uint8_t kind;
    char name[AX_NAME];
} blent_t;

static blent_t bl[BL_MAX] PLAT_SPARE;    /* the listing: 11 KiB, outside the SRAM budget */
static uint16_t bl_n;
static uint8_t bl_more;                  /* 1: the folder holds more than BL_MAX entries */
static uint8_t bl_done;                  /* 1: the listing is whole */
static uint8_t bl_busy, bl_err;          /* a listing being read; the last one could not be */
static uint32_t bl_clus;                 /* the folder listed (0: the stick's root) */
static uint32_t bl_parent;               /* the folder above it, as its own ".." entry names it (0: the root) */
static char bl_path[160];                /* where it is, as text ("/MUSIQUE/SOIREE") */
static fat_dir bl_dir;                   /* the listing in progress (600 bytes: not on the stack) */
static fat_dirent bl_e;

static uint8_t bl_kind(uint16_t i) { return bl[i].kind; }
static const char *bl_name(uint16_t i) { return bl[i].name; }
static uint32_t bl_cluster(uint16_t i) { return bl[i].cluster; }
static uint32_t bl_size(uint16_t i) { return bl[i].size; }

/* "a" before "b", without regard to case */
static int bl_less(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = ax_lower((unsigned char)*a), cb = ax_lower((unsigned char)*b);
        if (ca != cb)
            return ca < cb;
        a++;
        b++;
    }
    return *a == 0 && *b != 0;
}

static void bl_add(const char *name, uint32_t cluster, uint32_t size, uint8_t kind)
{
    uint16_t at, i;
    if (bl_n >= BL_MAX) {
        bl_more = 1;
        return;
    }
    for (i = 0; i < bl_n; i++) {
        if (kind < bl[i].kind || (kind == bl[i].kind && bl_less(name, bl[i].name)))
            break;
    }
    at = i;
    if (at < bl_n)
        ax_move(&bl[at + 1u], &bl[at], (uint32_t)(bl_n - at) * sizeof(blent_t));
    bl[at].cluster = cluster;
    bl[at].size = size;
    bl[at].kind = kind;
    ax_cpy(bl[at].name, name, sizeof bl[at].name);
    bl_n++;
}

static uint8_t bl_kind_of(const char *name, uint8_t attr)
{
    if (attr & 0x10u)
        return BL_DIR;
    if (ax_ends(name, ".m3u") || ax_ends(name, ".m3u8"))
        return BL_LIST;
    if (ax_ends(name, ".mp3"))
        return BL_MP3;
    return 0;
}

/* the path shown: the root (name 0), the folder above (".."), or a folder of the one listed */
static void bl_path_go(const char *name)
{
    uint32_t n = ax_len(bl_path);
    if (!name) {
        ax_cpy(bl_path, "/", sizeof bl_path);
        return;
    }
    if (n > 1u && bl_path[n - 1u] == '/')
        n--;                                 /* its final slash */
    while (n > 1u && bl_path[n - 1u] != '/')
        n--;                                 /* the last component off */
    if (name[0] == '.' && name[1] == '.' && !name[2]) {
        bl_path[n] = 0;
        return;
    }
    if (n && bl_path[n - 1u] != '/' && n + 1u < sizeof bl_path)
        bl_path[n++] = '/';
    ax_cpy(bl_path + n, name, sizeof bl_path - n);
}

/* start listing a folder (0: the root). Its entries come with bl_step */
static void bl_begin(uint32_t cluster, const char *name)
{
    bl_n = 0;
    bl_more = 0;
    bl_done = 0;
    bl_err = 0;
    bl_clus = cluster;
    bl_parent = 0;
    bl_path_go(name);
    bl_busy = fat_dir_open_clus(&stk.fat, &bl_dir, cluster) == 0;
    if (!bl_busy)
        bl_err = 1;
}

/* more of the listing: 1 while entries remain, 0 when it is whole, -1 when the stick could not be read */
static int bl_step(void)
{
    int r = 1, k;
    if (!bl_busy)
        return bl_err ? -1 : 0;
    for (k = 0; k < (int)BL_STEP; k++) {
        uint8_t kind;
        r = fat_dir_next(&bl_dir, &bl_e);
        if (r != 1)
            break;
        if ((bl_e.attr & 0x10u) && bl_e.name[0] == '.') {   /* "." and "..": the list has its own way up */
            if (bl_e.name[1] == '.')
                bl_parent = bl_e.cluster;
            continue;
        }
        kind = bl_kind_of(bl_e.name, bl_e.attr);
        if (kind)
            bl_add(bl_e.name, bl_e.cluster, bl_e.size, kind);
    }
    if (r == 1)
        return 1;
    bl_busy = 0;
    bl_done = 1;
    bl_err = r < 0;
    return r < 0 ? -1 : 0;
}

/* ---------------------------------------------------------------- playlists --- */

#define PL_MAX 256u
static struct {
    uint32_t cluster, size;
    char name[16];                   /* the file's name without its extension, for the screen */
} pl[PL_MAX] PLAT_POOL;                /* the playlist's entries: 6 KiB, in the audio area (zeroed at boot as .bss is) —
                                        * the ordinary RAM is full since the USB audio interface's own records */
static uint16_t pl_n;
static char pl_title[AX_NAME];       /* what was opened: a folder's name, a list's */
static uint8_t pl_on;                /* 1: a playlist is open */
static uint8_t pl_busy, pl_m3u, pl_listing, pl_fail;   /* being read: an M3U; its folder being listed; nothing came */
static uint32_t pl_from, pl_dir;     /* a folder: the file it starts at (0: the first); an M3U: its folder */
static char pl_want[AX_NAME];        /* its title, once it is open */

static void pl_push(uint32_t cluster, uint32_t size, const char *path)
{
    char stem[AX_NAME];
    if (pl_n >= PL_MAX)
        return;
    ax_display(stem, path, sizeof stem);
    pl[pl_n].cluster = cluster;
    pl[pl_n].size = size;
    ax_cpy(pl[pl_n].name, stem, sizeof pl[pl_n].name);
    pl_n++;
}

static void pl_clear(void)
{
    pl_n = 0;
    pl_on = 0;
    pl_title[0] = 0;
}

static int pl_finish(int ok)
{
    pl_busy = 0;
    pl_fail = ok ? 0 : 1;
    if (ok) {
        ax_cpy(pl_title, pl_want, sizeof pl_title);
        pl_on = 1;
    }
    return ok ? 0 : -1;
}

/* one character of an M3U line: UTF-8, or else a byte of a Windows code page (Latin-1's letters are where they are
 * in Unicode, the rest is the small table) */
static uint32_t m3u_cp(const char *p, uint32_t *len)
{
    static const uint16_t CP1252[32] = {
        0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D,
        0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A,
        0x153, 0x9D, 0x17E, 0x178
    };
    uint32_t c = (unsigned char)p[0];
    *len = 1;
    if (c < 0x80u)
        return c;
    if ((c & 0xE0u) == 0xC0u && ((unsigned char)p[1] & 0xC0u) == 0x80u) {
        *len = 2;
        return ((c & 0x1Fu) << 6) | ((unsigned char)p[1] & 0x3Fu);
    }
    if ((c & 0xF0u) == 0xE0u && ((unsigned char)p[1] & 0xC0u) == 0x80u && ((unsigned char)p[2] & 0xC0u) == 0x80u) {
        *len = 3;
        return ((c & 0x0Fu) << 12) | (((unsigned char)p[1] & 0x3Fu) << 6) | ((unsigned char)p[2] & 0x3Fu);
    }
    if ((c & 0xF8u) == 0xF0u && ((unsigned char)p[1] & 0xC0u) == 0x80u && ((unsigned char)p[2] & 0xC0u) == 0x80u &&
        ((unsigned char)p[3] & 0xC0u) == 0x80u) {
        *len = 4;
        return 0x3Fu;
    }
    if (c >= 0xA0u)
        return c;
    return CP1252[c - 0x80u];
}

/* does an M3U line name a file in the folder: both folded to ASCII, without regard to case. 0, or -1 */
static int m3u_find(const char *line, uint32_t dir_cluster, uint32_t *cluster, uint32_t *size)
{
#ifdef PLAT_HOST
#include <stdio.h>
#endif
    static fat_dir dir;
    static fat_dirent e;
    const char *p = line;
    uint32_t cur = dir_cluster, last_size = 0;
    int last = 0;
    if (p[0] && p[1] == ':')                       /* "C:\..." or "C:/...": the drive is the stick */
        p += 2;
    if (*p == '/' || *p == '\\')
        cur = 0;                                   /* from the root */
    for (;;) {
        char comp[FAT_NAME_MAX];
        uint32_t n = 0, cp, cl;
        int found = 0, r;
        while (*p == '/' || *p == '\\')
            p++;
        if (!*p)
            break;
        while (*p && *p != '/' && *p != '\\') {
            cp = m3u_cp(p, &cl);
            p += cl;
            if (n + 1u < sizeof comp)
                comp[n++] = cp < 0x80u ? (char)cp : fat_fold_ascii((uint16_t)cp);
        }
        comp[n] = 0;
        last = *p == 0;
        if (ax_ieq(comp, ".") || ax_ieq(comp, ".."))
            return -1;                             /* a list that walks up: not followed */
        if (fat_dir_open_clus(&stk.fat, &dir, cur))
            return -1;
        while ((r = fat_dir_next(&dir, &e)) == 1) {
#ifdef PLAT_HOST
            printf("    see '%s'\n", e.name);
#endif
            if (ax_ieq(e.name, comp)) {
                cur = e.cluster;
                last_size = e.size;
                found = 1;
                break;
            }
        }
#ifdef PLAT_HOST
        printf("  m3u_find dir %u comp '%s' found %d r %d\n", (unsigned)cur, comp, found, r);
#endif
        if (!found || r < 0)
            return -1;
        if (last && (e.attr & 0x10u))
            return -1;
    }
    if (!last)
        return -1;
    *cluster = cur;
    *size = last_size;
    return 0;
}

/* the bytes of an M3U file */
static uint8_t m3u_buf[2048];
static uint32_t m3u_cluster, m3u_size, m3u_off, m3u_pos, m3u_len;
static fat_hint m3u_hint;

static int m3u_char(void)
{
    int r;
    if (m3u_pos >= m3u_len) {
        if (m3u_off >= m3u_size)
            return -1;
        r = fat_read_h(&stk.fat, m3u_cluster, m3u_size, m3u_off, m3u_buf, sizeof m3u_buf, &m3u_hint);
        if (r <= 0)
            return -1;
        m3u_len = (uint32_t)r;
        m3u_off += (uint32_t)r;
        m3u_pos = 0;
    }
    return m3u_buf[m3u_pos++];
}

/* a folder as the playlist: its MP3s in the listing's order (the names', without regard to case). from: a file it
 * starts at (0: the first). Its tracks come with pl_step */
static void pl_begin_dir(uint32_t cluster, uint32_t from, const char *title)
{
    pl_clear();
    pl_fail = 0;
    pl_dir = cluster;
    pl_from = from;
    ax_cpy(pl_want, title, sizeof pl_want);
    if (cluster == bl_clus && bl_done) {
        pl_listing = 0;
    } else {
        bl_begin(cluster, title);                  /* the list page shows the folder that plays */
        pl_listing = 1;
    }
    pl_m3u = 0;
    pl_busy = 1;
}

/* an M3U file as the playlist: its lines name the tracks, each found on the stick. dir_cluster: its folder */
static void pl_begin_m3u(uint32_t cluster, uint32_t size, uint32_t dir_cluster, const char *title)
{
#ifdef PLAT_HOST
    printf("pl_begin_m3u cluster %u size %u dir %u\n", (unsigned)cluster, (unsigned)size, (unsigned)dir_cluster);
#endif
    pl_clear();
    pl_fail = 0;
    pl_dir = dir_cluster;
    pl_from = 0;
    ax_cpy(pl_want, title, sizeof pl_want);
    m3u_cluster = cluster;
    m3u_size = size;
    m3u_off = m3u_pos = m3u_len = 0;
    m3u_hint.idx = m3u_hint.clus = 0;
    pl_m3u = 1;
    pl_listing = 0;
    pl_busy = 1;
}

/* more of the playlist: 1 while it is being read, 0 when it is open, -1 when it holds nothing the stick has (or
 * the stick could not be read) */
static int pl_step(void)
{
    if (!pl_busy)
        return pl_fail ? -1 : 0;
    if (pl_listing) {
        if (bl_step() == 1)
            return 1;
        pl_listing = 0;
        if (bl_err)
            return pl_finish(0);
    }
    if (!pl_m3u) {
        uint16_t i;
        for (i = 0; i < bl_n; i++) {
            if (bl[i].kind == BL_MP3 && (!pl_from || bl[i].cluster == pl_from || pl_n))
                pl_push(bl[i].cluster, bl[i].size, bl[i].name);
        }
        return pl_finish(pl_n != 0);
    }
    {                                              /* one line of the list: a walk through the stick's folders */
        char line[FAT_NAME_MAX];
        uint32_t n = 0, s = 0;
        int c;
        do {
            c = m3u_char();
            if (c != '\r' && c != '\n' && c >= 0 && n + 1u < sizeof line)
                line[n++] = (char)c;               /* (the line's ends stay out of the names) */
        } while (c >= 0 && c != '\n');
        line[n] = 0;
        while (line[s] == ' ' || line[s] == '\t')
            s++;
        if (line[s] && line[s] != '#' && pl_n < PL_MAX) {
            uint32_t tc, ts;
            int fr = m3u_find(line + s, pl_dir, &tc, &ts);
#ifdef PLAT_HOST
            printf("pl_step line '%s' -> %d\n", line + s, fr);
#endif
            if (fr == 0)
                pl_push(tc, ts, line + s);
        }
        if (c >= 0)
            return 1;
    }
    return pl_finish(pl_n != 0);
}
