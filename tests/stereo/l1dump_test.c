/* Host test: the L1 dump (kennel/kn_l1dump.c) and its SysEx read (devupd/du.c DU_L1DUMP).
 * Fakes stand in for the firmware: L1 code behind kn_l1rt_read (DTEST), L1 data A behind plain loads, an in-memory
 * file system behind op1_file_*, the toast, free flash and R246's mode / key / transport bytes. Checks are on what the
 * player and the host see: the toasts, the one file and its bytes, and what the SysEx read returns.
 * Usage: l1dump_test [out-dir]: with out-dir, also writes kn_l1dump.bin (a good dump) and kn_l1dump_bad.bin (one byte
 * changed) there for tools/stereo/l1dump_check.py (tests/stereo/run.sh).
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#include "../../ext/kennel/synth_sdk/kennel/kn_l1dump.c"
#include "../../ext/kennel/synth_sdk/devupd/du.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the firmware's state ---- */
int32_t host_l1d_mode = 2, host_l1d_tape_run, host_l1d_album;
uint8_t host_l1d_shift, host_l1d_help, host_l1d_disk, host_l1d_stefan;
volatile uint32_t kn_l1rt[6], kn_dec[8];
static uint8_t code_img[0xC000], data_img[0x4000];
static uint32_t dtest_bytes, data_reads;
void kn_l1rt_read(uint32_t addr, uint8_t *out, uint32_t n)             /* DTEST: L1 code 0xFFA00000..0xFFA0C000 only */
{
    if (addr < 0xFFA00000u || addr + n > 0xFFA0C000u) { CHECK(0, "DTEST read outside L1 code: %#x + %u", addr, n); return; }
    memcpy(out, code_img + (addr - 0xFFA00000u), n);
    dtest_bytes += n;
}
void host_l1d_data_read(uint32_t addr, uint8_t *out, uint32_t n)       /* L1 data A; the audio thread keeps writing it */
{
    if (addr < 0xFF800000u || addr + n > 0xFF804000u) { CHECK(0, "data read outside L1 data A: %#x + %u", addr, n); return; }
    memcpy(out, data_img + (addr - 0xFF800000u), n);
    data_reads++;
    for (int i = 0; i < 0x4000; i += 97) data_img[i]++;                  /* changes after every read */
}
static uint32_t flash_free = 100u << 20;
uint32_t op1_flash_free(void) { return flash_free; }
static char toast[64];
static int toasts;
void op1_toast(const char *text) { snprintf(toast, sizeof toast, "%s", text); toasts++; }

/* ---- an in-memory file system ---- */
#define FILES 4
static struct { char path[128]; uint8_t *data; uint32_t size; int used; } fs[FILES];
static struct { int file, pos, open; } h[8];
static int opens_for_write, open_handles, write_calls, fail_write_at = -1, biggest_write;
static char written_paths[256];
static int find(const char *p) { for (int i = 0; i < FILES; i++) if (fs[i].used && !strcmp(fs[i].path, p)) return i; return -1; }
int op1_file_open(const char *path, int flags)
{
    int f = find(path);
    if (flags & OP1_FILE_ACCESS) {
        opens_for_write++;
        if (!strstr(written_paths, path)) { strcat(written_paths, path); strcat(written_paths, ";"); }
    }
    if (f < 0) {
        if (!(flags & OP1_FILE_CREATE)) return -1;
        for (f = 0; f < FILES && fs[f].used; f++) ;
        fs[f].used = 1; snprintf(fs[f].path, sizeof fs[f].path, "%s", path); fs[f].size = 0;
        fs[f].data = calloc(1, 1 << 20);
    }
    if (flags & OP1_FILE_TRUNC) fs[f].size = 0;
    for (int i = 0; i < 8; i++) if (!h[i].open) { h[i].open = 1; h[i].file = f; h[i].pos = 0; open_handles++; return 100 + i; }
    return -1;
}
int op1_file_close(int fd) { if (fd < 100 || !h[fd - 100].open) return -1; h[fd - 100].open = 0; open_handles--; return 0; }
int op1_file_read(int fd, void *dst, int len)
{
    const int f = h[fd - 100].file, pos = h[fd - 100].pos;
    const int n = (int)fs[f].size - pos < len ? (int)fs[f].size - pos : len;
    memcpy(dst, fs[f].data + pos, (size_t)n); h[fd - 100].pos += n;
    return n;
}
int op1_file_write(int fd, const void *src, int len)
{
    if (write_calls++ == fail_write_at) return -1;
    if (len > biggest_write) biggest_write = len;
    const int f = h[fd - 100].file, pos = h[fd - 100].pos;
    memcpy(fs[f].data + pos, src, (size_t)len); h[fd - 100].pos += len;
    if ((uint32_t)h[fd - 100].pos > fs[f].size) fs[f].size = (uint32_t)h[fd - 100].pos;
    return len;
}
int32_t op1_file_seek(int fd, int32_t off, int whence)
{
    const int f = h[fd - 100].file;
    h[fd - 100].pos = whence == 2 ? (int)fs[f].size + off : whence == 1 ? h[fd - 100].pos + off : off;
    return h[fd - 100].pos;
}
int op1_file_unlink(const char *path) { const int f = find(path); if (f < 0) return -1; fs[f].used = 0; free(fs[f].data); return 0; }

/* ---- helpers ---- */
static uint32_t ref_crc32(const uint8_t *p, uint32_t n)                /* zlib CRC-32, written apart from du.c's */
{
    uint32_t t[256];
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1; t[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = t[(c ^ *p++) & 0xFF] ^ c >> 8;
    return ~c;
}
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void press(int code) { kn_l1dump_key(code, 1); }
static int combo(void)                                                  /* Shift + HELP held, T4 pressed and released */
{
    host_l1d_shift = host_l1d_help = 1;
    const int a = kn_l1dump_key(KEY_T4, 1), b = kn_l1dump_key(KEY_T4, 0);
    host_l1d_shift = host_l1d_help = 0;
    return a && b;
}
static int run_passes(int max) { int n = 0; while (n < max) { kn_l1dump_service(); n++; if (fd < 0) break; } return n; }
static void reset_fs(void) { for (int i = 0; i < FILES; i++) if (fs[i].used) op1_file_unlink(fs[i].path); written_paths[0] = 0; opens_for_write = 0; }
#define DUMP_SIZE (KN_L1DUMP_HDR + 0xC000u + 0x4000u)

static void test_keys(void)
{
    CHECK(combo(), "tape mode, Shift + HELP + T4: press and release taken");
    kn_l1dump_service(); run_passes(100);                               /* (the dump it asked for) */
    host_l1d_shift = 1;
    CHECK(!kn_l1dump_key(KEY_T4, 1) && !kn_l1dump_key(KEY_T4, 0), "Shift + T4 alone (mute) goes on");
    host_l1d_shift = 0; host_l1d_help = 1;
    CHECK(!kn_l1dump_key(KEY_T4, 1) && !kn_l1dump_key(KEY_T4, 0), "HELP + T4 alone goes on");
    host_l1d_shift = 1; host_l1d_mode = 1;
    CHECK(!kn_l1dump_key(KEY_T4, 1) && !kn_l1dump_key(KEY_T4, 0), "not in tape mode: goes on");
    host_l1d_mode = 2;
    CHECK(!kn_l1dump_key(0x08, 1) && !kn_l1dump_key(0x08, 0), "Shift + HELP + T3: goes on");
    host_l1d_shift = host_l1d_help = 0;
    press(KEY_T4);
    CHECK(!kn_l1dump_key(KEY_T4, 0), "a release whose press went on goes on");
    host_l1d_shift = host_l1d_help = 1;
    CHECK(kn_l1dump_key(KEY_T4, 1), "combo press");
    host_l1d_shift = host_l1d_help = 0;
    CHECK(kn_l1dump_key(KEY_T4, 0), "its release is taken after Shift and HELP went up first");
    run_passes(100);
    toasts = 0;
    for (int i = 0; i < 5; i++) kn_l1dump_service();
    CHECK(toasts == 0, "no key, no dump: %d toasts", toasts);
}

static void test_dump(const char *out)
{
    reset_fs();
    for (unsigned i = 0; i < sizeof code_img; i++) code_img[i] = (uint8_t)(i * 7 + (i >> 9));
    for (unsigned i = 0; i < sizeof data_img; i++) data_img[i] = (uint8_t)(i ^ 0x5A);
    kn_l1rt[3] = 1; kn_dec[0] = 1; host_l1d_stefan = 1;
    dtest_bytes = data_reads = 0; biggest_write = 0; toasts = 0; toast[0] = 0;
    CHECK(combo(), "combo");
    kn_l1dump_service();
    const int f = find(KN_L1DUMP_PATH);
    CHECK(f >= 0 && fs[f].size < DUMP_SIZE && fd >= 0, "one pass writes part of the dump");
    CHECK(f >= 0 && memcmp(fs[f].data, "KNL1DUMP", 8), "no magic until the end: a dump cut short is not a dump");
    CHECK(toasts == 0, "no toast yet");
    const int passes = 1 + run_passes(1000);
    CHECK(passes == 32, "64 KiB in 2 KiB steps: %d passes", passes);
    CHECK(biggest_write <= 2048, "bounded work: biggest write %d", biggest_write);
    CHECK(!strcmp(toast, "L1 dump saved") && toasts == 1, "toast: '%s' (%d)", toast, toasts);
    CHECK(dtest_bytes == 0xC000, "L1 code read once through DTEST: %u bytes", dtest_bytes);
    CHECK(open_handles == 0, "no handle left open (%d)", open_handles);
    CHECK(!strcmp(written_paths, KN_L1DUMP_PATH ";"), "writes only the dump file: %s", written_paths);

    const uint8_t *d = fs[f].data;
    CHECK(fs[f].size == DUMP_SIZE, "size %u", fs[f].size);
    CHECK(!memcmp(d, "KNL1DUMP", 8) && le32(d + 8) == 1 && le32(d + 12) == 2, "magic, version, sections");
    CHECK(le32(d + 16) == (1u | 1u << 8 | 1u << 16), "notes: pokes, decimator, STEFAN: %#x", le32(d + 16));
    CHECK(le32(d + 20) == 0xFFA00000u && le32(d + 24) == 0xC000u, "section 0: L1 code");
    CHECK(le32(d + 32) == 0xFF800000u && le32(d + 36) == 0x4000u, "section 1: L1 data A");
    CHECK(le32(d + 44) == ref_crc32(d, 44), "header CRC");
    CHECK(!memcmp(d + 48, code_img, 0xC000), "L1 code bytes");
    CHECK(le32(d + 28) == ref_crc32(d + 48, 0xC000) && le32(d + 28) == ref_crc32(code_img, 0xC000), "L1 code CRC");
    CHECK(le32(d + 40) == ref_crc32(d + 48 + 0xC000, 0x4000), "L1 data CRC over the bytes written (data moved %u times)", data_reads);

    if (out) {
        char p[512];
        snprintf(p, sizeof p, "%s/kn_l1dump.bin", out);
        FILE *o = fopen(p, "wb"); fwrite(d, 1, fs[f].size, o); fclose(o);
        snprintf(p, sizeof p, "%s/kn_l1dump_bad.bin", out);
        o = fopen(p, "wb"); fwrite(d, 1, fs[f].size, o); fseek(o, 48 + 0x2000, SEEK_SET); fputc(d[48 + 0x2000] ^ 1, o); fclose(o);
    }
}

static void test_refusals(void)
{
    struct { int32_t run, album; uint8_t disk; uint32_t free; const char *say; } r[] = {
        { 2, 0, 0, 100u << 20, "L1 dump: stop the tape first" },     /* playing */
        { 1, 0, 0, 100u << 20, "L1 dump: stop the tape first" },     /* recording */
        { 0, 6, 0, 100u << 20, "L1 dump: stop the tape first" },     /* album recording */
        { 0, 0, 1, 100u << 20, "L1 dump: not in disk mode" },
        { 0, 0, 0, 7u << 20, "L1 dump: flash full" },
    };
    for (unsigned i = 0; i < sizeof r / sizeof r[0]; i++) {
        reset_fs(); toasts = 0;
        host_l1d_tape_run = r[i].run; host_l1d_album = r[i].album; host_l1d_disk = r[i].disk; flash_free = r[i].free;
        combo(); run_passes(100);
        CHECK(!strcmp(toast, r[i].say) && toasts == 1, "refusal %u: '%s'", i, toast);
        CHECK(opens_for_write == 0 && find(KN_L1DUMP_PATH) < 0, "refusal %u: no file touched", i);
    }
    host_l1d_tape_run = host_l1d_album = 0; host_l1d_disk = 0; flash_free = 100u << 20;
}

static void test_cut_short(void)
{
    reset_fs(); toasts = 0;                                             /* play pressed during the dump */
    combo(); kn_l1dump_service(); kn_l1dump_service(); kn_l1dump_service();
    host_l1d_tape_run = 2; kn_l1dump_service(); host_l1d_tape_run = 0;
    CHECK(fd < 0 && find(KN_L1DUMP_PATH) < 0, "tape started: dump stopped, file removed");
    CHECK(!strcmp(toast, "L1 dump: stop the tape first") && toasts == 1, "toast '%s'", toast);
    reset_fs(); toasts = 0;                                             /* disk mode during the dump */
    combo(); kn_l1dump_service(); host_l1d_disk = 1; kn_l1dump_service(); host_l1d_disk = 0;
    CHECK(fd < 0 && find(KN_L1DUMP_PATH) < 0 && !strcmp(toast, "L1 dump: not in disk mode"), "disk mode: stopped, removed");
    for (int at = 0; at <= 33; at += 11) {                              /* a write fails: the header, a chunk, the header at the end */
        reset_fs(); toasts = 0; write_calls = 0; fail_write_at = at;
        combo(); run_passes(100); fail_write_at = -1;
        CHECK(fd < 0 && find(KN_L1DUMP_PATH) < 0, "write %d failed: no file", at);
        CHECK(!strcmp(toast, "L1 dump failed") && toasts == 1 && open_handles == 0, "write %d failed: '%s'", at, toast);
    }
}

static FILE *rec;                                                       /* the replies, for tests/stereo/l1dump_fetch_test.mjs */
static int du_read(du_session *s, uint32_t off, uint8_t *status, uint32_t *total, uint8_t *data)   /* one L1DUMP request */
{
    uint8_t msg[DU_MAX_MSG], rep[DU_MAX_MSG], pl[DU_MAX_MSG], o[4] = { (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24) };
    const int n = du_build(msg, DU_L1DUMP, 5, o, 4), r = du_handle(s, msg, n, rep);
    CHECK(r > 0 && r <= DU_USB_MAX_MSG && rep[5] == (DU_L1DUMP | DU_REPLY), "reply: %d bytes, cmd %#x", r, rep[5]);
    if (rec) { fwrite(o, 1, 4, rec); fputc(r, rec); fwrite(rep, 1, (size_t)r, rec); }   /* u32 offset, u8 length, the reply */
    const int k = du_unpack7(rep + 8, r - 9, pl);
    *status = pl[0]; *total = k >= 5 ? le32(pl + 1) : 0;
    if (k > 5) memcpy(data, pl + 5, (size_t)(k - 5));
    return k > 5 ? k - 5 : 0;
}
static int fs_dump_read(void *c, uint32_t off, uint8_t *out, int cap, uint32_t *total) { (void)c; return kn_l1dump_read(off, out, cap, total); }

static void test_sysex_read(const char *out)
{
    reset_fs(); combo(); run_passes(100);
    if (out) { char p[512]; snprintf(p, sizeof p, "%s/l1dump_replies.bin", out); rec = fopen(p, "wb"); }
    const int f = find(KN_L1DUMP_PATH);
    static const du_fs with = { .dump_read = fs_dump_read }, without = { 0 };
    static du_session s;
    du_init(&s, &with);
    static uint8_t got[DUMP_SIZE + 64];
    uint32_t off = 0, total = 0; uint8_t st = 0; int msgs = 0;
    for (;;) {
        const int n = du_read(&s, off, &st, &total, got + off);
        msgs++;
        if (st != DU_OK || !n) break;
        off += (uint32_t)n;
    }
    CHECK(st == DU_OK && total == DUMP_SIZE && off == DUMP_SIZE, "read to the end: status %d, %u of %u", st, off, total);
    CHECK(f >= 0 && !memcmp(got, fs[f].data, DUMP_SIZE), "the host gets the file's bytes (%d messages)", msgs);
    if (rec) {                                                          /* and the file they came from */
        fclose(rec); rec = 0;
        char p[512]; snprintf(p, sizeof p, "%s/l1dump_served.bin", out);
        FILE *o = fopen(p, "wb"); fwrite(fs[f].data, 1, fs[f].size, o); fclose(o);
    }
    uint8_t buf2[64];
    du_read(&s, DUMP_SIZE + 1, &st, &total, buf2);
    CHECK(st == DU_E_OFFSET && total == DUMP_SIZE, "offset past the end: status %d", st);
    combo(); kn_l1dump_service();                                       /* a dump being written */
    du_read(&s, 0, &st, &total, buf2);
    CHECK(st == DU_E_IO, "while a dump is written: status %d", st);
    run_passes(100);
    reset_fs();
    du_read(&s, 0, &st, &total, buf2);
    CHECK(st == DU_E_IO && open_handles == 0, "no file: status %d", st);
    du_init(&s, &without);
    du_read(&s, 0, &st, &total, buf2);
    CHECK(st == DU_E_FORMAT, "a core without it: status %d", st);
}

int main(int argc, char **argv)
{
    CHECK(ref_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u, "reference CRC-32");
    test_keys();
    test_dump(argc > 1 ? argv[1] : 0);
    test_refusals();
    test_cut_short();
    test_sysex_read(argc > 1 ? argv[1] : 0);
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
