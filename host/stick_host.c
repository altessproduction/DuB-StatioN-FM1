/* SPDX-License-Identifier: MPL-2.0 */
/* DuBStatioN: the simulator's USB stick. A disk image file stands behind the six msc_host_* calls the device's platform
 * gives the stick library (felucca-bsp's bulk-only mass storage): "stick FILE" puts one in the port, "stick out"
 * takes it out. A command costs the main loop FM1B_HOST_STICK_CMD_US (2 ms) and a sector FM1B_HOST_STICK_SEC_US
 * (150 us) by default: a slow stick on a full-speed port. The main loop waits that long after its pass (sim_stall),
 * as the device's does while its read is answered. Host only: app.c includes it after the engine. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *sh_f;                       /* the image: 512-byte sectors */
static uint8_t sh_present;
static uint32_t sh_blocks, sh_tag, sh_left, sh_done;
static uint8_t sh_cdb[16];
static uint8_t sh_csw;                   /* 1: a command was taken, its status is still to go out */
static uint8_t sh_fail;                  /* ... and it failed: its status says so */
static int sh_cmd_us = -1, sh_sec_us = -1;
static uint32_t sh_cmds, sh_secs, sh_bad;
static char sh_path[1024];

static int sh_env(const char *k, int def, int *cache)
{
    if (*cache < 0) {
        const char *v = getenv(k);
        *cache = v ? atoi(v) : def;
    }
    return *cache;
}

static void sh_stall(uint32_t sectors)
{
    uint64_t us = (uint64_t)sh_env("FM1B_HOST_STICK_CMD_US", 2000, &sh_cmd_us) +
                  (uint64_t)sectors * (uint64_t)sh_env("FM1B_HOST_STICK_SEC_US", 150, &sh_sec_us);
    host_stall_us += us;
    host_stall_total_us += us;
}

static uint32_t sh_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int msc_host_connected(void) { return sh_present && sh_f ? 1 : 0; }
uint8_t msc_host_ep_in(void) { return 1; }
uint8_t msc_host_ep_out(void) { return 2; }

/* the command block: 'USBC', its tag, the bytes it asks for, the CDB */
int msc_host_bulk_out(uint8_t ep, const void *buf, uint16_t len, uint16_t *got)
{
    const uint8_t *b = buf;
    (void)ep;
    *got = len;
    if (!sh_present || !sh_f)
        return -1;
    sh_cmds++;
    sh_stall(0);
    if (len != 31u || memcmp(b, "USBC", 4u) != 0) {
        sh_bad++;
        return -1;
    }
    sh_tag = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
    sh_left = (uint32_t)b[8] | ((uint32_t)b[9] << 8) | ((uint32_t)b[10] << 16) | ((uint32_t)b[11] << 24);
    memcpy(sh_cdb, b + 15, 16);
    sh_done = 0;
    sh_fail = 0;
    sh_csw = 1;
    return 0;
}

/* what the command asks for, then its status ('USBS', the same tag, nothing left over, 0) */
int msc_host_bulk_in(uint8_t ep, void *buf, uint16_t len, uint16_t *got)
{
    uint8_t *o = buf;
    uint32_t n, lba, cnt, at;
    (void)ep;
    *got = 0;
    if (!sh_present || !sh_f)
        return -1;
    if (sh_left) {
        sh_secs += (sh_left + 511u) / 512u;
        sh_stall((sh_left + 511u) / 512u);
        n = sh_left < len ? sh_left : len;
        memset(o, 0, n);
        lba = sh_be32(sh_cdb + 2);
        cnt = ((uint32_t)sh_cdb[7] << 8) | (uint32_t)sh_cdb[8];
        if (sh_cdb[0] == 0x28u) {                       /* READ(10): sectors of the image */
            if (lba + cnt > sh_blocks) {
                sh_fail = 1;
            } else {
                at = (lba + sh_done / 512u) * 512u + sh_done % 512u;
                if (fseek(sh_f, (long)at, SEEK_SET) != 0 || fread(o, 1, n, sh_f) != n)
                    sh_fail = 1;
            }
        } else if (sh_cdb[0] == 0x25u) {                /* READ CAPACITY(10) */
            uint32_t last = sh_blocks ? sh_blocks - 1u : 0u, k;
            for (k = 0; k < 4u; k++)
                o[k] = (uint8_t)(last >> (24 - 8 * k));
            for (k = 0; k < 4u; k++)
                o[4 + k] = (uint8_t)(512u >> (24 - 8 * k));
        } else if (sh_cdb[0] == 0x12u) {                /* INQUIRY: a removable disk */
            o[0] = 0x00;
            o[1] = 0x80;
            o[2] = 0x02;
            o[4] = 31;
            memcpy(o + 8, "DuBStati", 8);
            memcpy(o + 16, "SIM STICK    ", 12);
            memcpy(o + 32, "1.0 ", 4);
        }
        /* the rest (REQUEST SENSE and a command the stick does not know): zeros */
        sh_left -= n;
        sh_done += n;
        if (sh_fail) {                                    /* its status says it failed */
            sh_left = 0;
            sh_bad++;
            sh_csw = 1;
        }
        *got = (uint16_t)n;
        return 0;
    }
    if (!sh_csw)
        return -1;
    memset(o, 0, 13);
    memcpy(o, "USBS", 4u);
    o[4] = (uint8_t)sh_tag;
    o[5] = (uint8_t)(sh_tag >> 8);
    o[6] = (uint8_t)(sh_tag >> 16);
    o[7] = (uint8_t)(sh_tag >> 24);
    o[12] = sh_fail;
    sh_csw = 0;
    *got = 13u;
    return len == 13u ? 0 : -1;
}

int msc_host_reset(void)
{
    sh_csw = 0;
    sh_fail = 0;
    sh_left = 0;
    return 0;
}

/* the stick that goes in the port: a disk image, its path as written or from the run's directory */
static int sh_open(const char *name)
{
    FILE *f;
    long sz;
    uint32_t n;
    if (name[0] == '/') {
        ax_cpy(sh_path, name, sizeof sh_path);
    } else {
        ax_cpy(sh_path, plat_host_dir, sizeof sh_path);
        n = ax_len(sh_path);
        if (n && sh_path[n - 1u] != '/')
            ax_cat(sh_path, "/", sizeof sh_path);
        ax_cat(sh_path, name, sizeof sh_path);
    }
    f = fopen(sh_path, "rb");
    if (!f) {
        printf("stick: %s cannot be opened\n", sh_path);
        return 0;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 512) {
        fclose(f);
        printf("stick: %s is not a disk image\n", sh_path);
        return 0;
    }
    if (sh_f)
        fclose(sh_f);
    sh_f = f;
    sh_blocks = (uint32_t)sz / 512u;
    sh_present = 1;
    sh_csw = 0;
    sh_fail = 0;
    sh_left = 0;
    printf("stick: %s, %u sectors\n", sh_path, (unsigned)sh_blocks);
    return 1;
}

static void sh_close(void)
{
    if (sh_f)
        fclose(sh_f);
    sh_f = 0;
    sh_present = 0;
    sh_csw = 0;
    sh_fail = 0;
    sh_left = 0;
}
