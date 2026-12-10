/* L1 dump (kn_l1dump.h, docs/stereo/l1-dump.md): R246's L1 code as it runs, decrypted, into KN_L1DUMP_PATH.
 *
 * Asked for over USB only (the devupd command 16 L1MAKE, from tools/stereo/l1dump_fetch.html), never at boot and
 * never by a key. kn_l1dump_ask answers the host and sets a flag; the main loop writes the file in 2 KiB steps, one a
 * pass: L1 code through DTEST (kn_l1rt_read: interrupts off around each 8-byte block, as at boot), L1 data A's SRAM
 * half with plain loads. Refused, or stopped with the file removed, while the tape runs, the album records or disk
 * mode is on; refused under 8 MiB of free flash. It writes that one file and nothing else.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma GCC optimize("no-tree-loop-distribute-patterns")          /* the firmware has no memcpy / memset */
#include "kn_l1dump.h"
#include "kn_l1rt.h"
#include "kn_dec.h"
#include "../op1_feature.h"
#include "../op1_feature_tape.h"
#include "../devupd/du.h"
#include "../kn_mem.h"

#ifdef OP1_HOST                                                   /* tests/stereo/l1dump_test.c */
extern int32_t host_l1d_tape_run, host_l1d_album;
extern uint8_t host_l1d_disk, host_l1d_stefan;
void host_l1d_data_read(uint32_t addr, uint8_t *out, uint32_t n);
#define TAPE_RUN      host_l1d_tape_run
#define ALBUM_STATE   host_l1d_album
#define DISK_ACTIVE   host_l1d_disk
#define STEFAN_ON     host_l1d_stefan
#define data_read     host_l1d_data_read
#else
#define TAPE_RUN      (*(volatile int32_t *)0xFF802960)           /* 0 stopped, 1 recording, 2 playing, 3 shuttle */
#define ALBUM_STATE   (*(volatile int32_t *)0xFF9002B4)           /* 6 / 7 recording */
#define DISK_ACTIVE   (*(volatile uint8_t *)0xFF906EF9)
extern volatile uint8_t tm_on;                                    /* tape/tm.c */
#define STEFAN_ON     tm_on
static void data_read(uint32_t addr, uint8_t *out, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)addr;
    for (uint32_t i = 0; i < n; i++) out[i] = p[i];
}
#endif
#define CHUNK    2048u
#define FREE_MIN (8u << 20)                                       /* the tapes' margin (kn_tapes.c) */

/* What the file holds, in order. L1 code: kn_l1rt.c L1_LO..L1_HI (link.ld puts kennel's .l1tramp at its free end).
 * L1 data A 0xFF800000..0xFF804000 is SRAM (R246's kernel stack ends at 0xFF803FB0, kn_astack.h); it holds the tape
 * record state (docs/stereo/r246-record-storage.md): run 0xFF802960, track 0xFF802964, speed 0xFF8029D0, the take's
 * extent 0xFF8029E4 / E8 and flag 0xFF8029EC, the recorded bus 0xFF800BB4, the record meter 0xFF801084. */
static const struct { uint32_t addr, len; void (*read)(uint32_t addr, uint8_t *out, uint32_t n); } sec[] = {
    { 0xFFA00000u, 0xC000u, kn_l1rt_read },
    { 0xFF800000u, 0x4000u, data_read },
};
#define NSEC (sizeof sec / sizeof sec[0])
_Static_assert(KN_L1DUMP_HDR == 24 + 12 * NSEC, "header size");

static volatile uint8_t asked;                                    /* kn_l1dump_ask -> main loop */
static uint8_t state = DU_L1_IDLE, last_why = DU_L1_NONE;         /* what the host is told (du.h L1MAKE) */
static int fd = -1;                                               /* a dump is being written */
static unsigned at_sec;
static uint32_t at_off, crc[NSEC];
static uint8_t buf[CHUNK] kn_farbss;

static uint32_t dump_size(void)
{
    uint32_t n = KN_L1DUMP_HDR;
    for (unsigned i = 0; i < NSEC; i++) n += sec[i].len;
    return n;
}
static int reason(void)                                           /* why no dump can run now, DU_L1_NONE if one can */
{
    if (DISK_ACTIVE) return DU_L1_DISK;
    if (TAPE_RUN != 0 || ALBUM_STATE == 6 || ALBUM_STATE == 7) return DU_L1_TAPE;
    return DU_L1_NONE;
}
static int reason_start(void)                                     /* and the room a whole dump needs (a read, no write) */
{
    const int why = reason();
    return !why && op1_flash_free() < FREE_MIN ? DU_L1_FULL : why;
}
static const char *say(int why)
{
    return why == DU_L1_TAPE ? "L1 dump: stop the tape first" :
           why == DU_L1_DISK ? "L1 dump: not in disk mode" :
           why == DU_L1_FULL ? "L1 dump: flash full" :
           why == DU_L1_RUNNING ? "L1 dump: already running" : "L1 dump failed";
}
static void failed(int why) { state = DU_L1_FAILED; last_why = (uint8_t)why; op1_toast(say(why)); }

int kn_l1dump_ask(void)
{
    if (fd >= 0 || asked) { op1_toast(say(DU_L1_RUNNING)); return DU_L1_RUNNING; }
    const int why = reason_start();
    if (why) { op1_toast(say(why)); return why; }
    state = DU_L1_BUSY; last_why = DU_L1_NONE; asked = 1;         /* the main loop writes the file */
    return DU_L1_NONE;
}

int kn_l1dump_state(int *why, uint32_t *done, uint32_t *total)
{
    *why = last_why;
    *total = dump_size();
    if (fd >= 0) {
        *done = KN_L1DUMP_HDR + at_off;
        for (unsigned i = 0; i < at_sec; i++) *done += sec[i].len;
    } else *done = state == DU_L1_SAVED ? *total : 0;
    return state;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void stop(int why)                                         /* a dump cut short: no file stays */
{
    op1_file_close(fd);
    fd = -1;
    op1_file_unlink(KN_L1DUMP_PATH);
    failed(why);
}
static void start(void)
{
    const int why = reason_start();                               /* checked again: the tape may have started since */
    if (why) { failed(why); return; }
    fd = op1_file_open(KN_L1DUMP_PATH, OP1_FILE_WRITE | OP1_FILE_CREATE | OP1_FILE_TRUNC);
    if (fd < 0) { failed(DU_L1_IO); return; }
    for (unsigned i = 0; i < KN_L1DUMP_HDR; i++) buf[i] = 0;      /* the header's room, filled at the end */
    if (op1_file_write(fd, buf, KN_L1DUMP_HDR) != (int)KN_L1DUMP_HDR) { stop(DU_L1_IO); return; }
    at_sec = 0; at_off = 0;
    for (unsigned i = 0; i < NSEC; i++) crc[i] = 0;
}
static int write_header(void)
{
    static const char magic[8] = { 'K', 'N', 'L', '1', 'D', 'U', 'M', 'P' };
    uint8_t h[KN_L1DUMP_HDR];
    for (int i = 0; i < 8; i++) h[i] = (uint8_t)magic[i];
    put32(h + 8, KN_L1DUMP_VERSION);
    put32(h + 12, NSEC);
    put32(h + 16, (kn_l1rt[3] & 0xFF) | (kn_dec[0] & 0xFF) << 8 | (uint32_t)(STEFAN_ON != 0) << 16);
    for (unsigned i = 0; i < NSEC; i++) {
        put32(h + 20 + 12 * i, sec[i].addr); put32(h + 24 + 12 * i, sec[i].len); put32(h + 28 + 12 * i, crc[i]);
    }
    put32(h + KN_L1DUMP_HDR - 4, du_crc32(0, h, KN_L1DUMP_HDR - 4));
    return op1_file_seek(fd, 0, 0) == 0 && op1_file_write(fd, h, KN_L1DUMP_HDR) == (int)KN_L1DUMP_HDR;
}

void kn_l1dump_service(void)
{
    if (asked) { asked = 0; if (fd < 0) start(); }
    if (fd < 0) return;
    const int why = reason();
    if (why) { stop(why); return; }
    const uint32_t left = sec[at_sec].len - at_off, n = left < CHUNK ? left : CHUNK;
    sec[at_sec].read(sec[at_sec].addr + at_off, buf, n);
    crc[at_sec] = du_crc32(crc[at_sec], buf, n);
    if (op1_file_write(fd, buf, (int)n) != (int)n) { stop(DU_L1_IO); return; }
    at_off += n;
    if (at_off < sec[at_sec].len) return;
    at_off = 0;
    if (++at_sec < NSEC) return;
    if (!write_header()) { stop(DU_L1_IO); return; }
    const int closed = op1_file_close(fd);
    fd = -1;
    if (closed) { op1_file_unlink(KN_L1DUMP_PATH); failed(DU_L1_IO); return; }
    state = DU_L1_SAVED; last_why = DU_L1_NONE;
    op1_toast("L1 dump saved");
}

int kn_l1dump_read(uint32_t off, uint8_t *out, int cap, uint32_t *total)
{
    *total = 0;
    if (fd >= 0) return -1;
    const int f = op1_file_open(KN_L1DUMP_PATH, OP1_FILE_READ);
    if (f < 0) return -1;
    const int32_t end = op1_file_seek(f, 0, 2);
    int n = -1;
    if (end >= 0) {
        *total = (uint32_t)end;
        if (off <= (uint32_t)end && op1_file_seek(f, (int32_t)off, 0) == (int32_t)off)
            n = op1_file_read(f, out, (uint32_t)end - off < (uint32_t)cap ? (int)((uint32_t)end - off) : cap);
    }
    op1_file_close(f);
    return n;
}
