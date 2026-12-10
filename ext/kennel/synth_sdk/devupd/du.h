/* Development update over SysEx (docs/35): protocol, staging + manifest, guarded boot-area flasher.
 * Pure C: file access and NAND access go through callbacks, so the same code runs in the host tests (in-memory
 * file system, fake NAND) and later in the firmware (YAFFS2 API, nand.cpp primitives).
 * Hard rule: NAND blocks 0..3 (te-boot) are never erased or written; every NAND call passes du_guard(). */
#ifndef DU_H
#define DU_H
#include <stdint.h>

/* ---- SysEx framing: F0 00 20 76 7D <cmd> <seq lo> <seq hi> <7-bit packed payload> F7 ---- */
#define DU_SYSEX_HDR      5                 /* F0 00 20 76 7D */
#define DU_MAX_MSG        256               /* the firmware's SysEx buffer has no length check: stay well below */
#define DU_MAX_DATA       192               /* raw bytes per DATA message (offset 4 + data packed -> <= 230 bytes) */
enum { DU_HELLO = 1, DU_BEGIN = 2, DU_DATA = 3, DU_END = 4, DU_COMMIT = 5, DU_ABORT = 6,
       DU_LIST = 7, DU_OFF_GET = 8, DU_OFF_SET = 9,             /* 7..9: kennel inventory (docs/inventory.md) */
       DU_DELETE = 10, DU_RESTART = 11,                         /* 10, 11: plugin files (docs/inventory.md) */
       DU_STAT = 12,                                            /* 12: CRC of the core file on the OP-1 (core patches) */
       DU_PRESET_APPLY = 13, DU_PRESET_LIST = 14,               /* 13, 14: presets applied live, the list (bit 32) */
       DU_L1DUMP = 15,                                          /* 15: the L1 dump file (op1-stereo, du_fs.dump_read) */
       DU_L1MAKE = 16,                                          /* 16: make one, and its state (du_fs.dump_ask; below) */
       DU_STATS = 17 };                                         /* 17: read a group of counters (du_fs.stats_read; below) */
#define DU_CAP_INVENTORY  1                 /* HELLO reply byte 4 (after the u32 version): LIST / OFF_GET / OFF_SET */
#define DU_CAP_PLUGINS    2                 /* plugins/ paths, DELETE, RESTART; LIST header has the core's CRC */
#define DU_CAP_PATCH      4                 /* STAT, and OP1_vdk.ldr.knp: the new core as a patch of the one on disk */
#define DU_CAP_FILE_PATCH 8                 /* STAT on content/ paths, and content/<file>.knp: a patch of that file */
#define DU_CAP_PRESETS    16                /* presets/<synth|drum>/<folder>/<name>.aif and DELETE of them (du_fs.presets) */
#define DU_CAP_PRESET_LIVE 32               /* PRESET_APPLY (no restart) and PRESET_LIST (du_fs.preset_start / preset_list) */
#define DU_CAP_DX_BANKS   64                /* user/dx/<name>.syx and DELETE of them (du_fs.dx_banks; below) */
#define DU_CAP_FOREIGN    128               /* the plugin bridge is linked: its own paths (kn_foreign_path_ok) and DELETE of
                                               them and of its bundled content/ files (kn_foreign_bundle_ok); the last free
                                               bit of byte 4 */
#define DU_PRESET_LIST_MAX 72              /* PRESET_LIST payload bytes after the status (a 92-byte message) */
#define DU_PRESET_QUEUE   "/yaffs2/op1r_stage/presets.q"  /* a live apply's manifest: its stage files are the queue */
#define DU_PATCH_PATH     "OP1_vdk.ldr.knp" /* staged path of a core patch (applied to /yaffs2/OP1_vdk.ldr at boot) */
#define DU_PATCH_EXT      ".knp"            /* content/<file>.knp: the new content/<file> as a patch of the OP-1's copy */
#define DU_STAT_MAX       0x40000           /* bytes per STAT: the main loop reads at most 256 KB at a time */
#define DU_DELETED        0xFFFFFFFFu       /* du_file.size of a staged delete */
#define DU_USB_MAX_MSG    96                /* the OP-1's USB-MIDI input stops on longer SysEx: inventory replies fit */
#define DU_INV_CHUNK      64                /* bytes per LIST / OFF_GET reply (status + u32 + 64 -> 88-byte message) */
#define DU_OFF_MAX        1023              /* "kennel.off" length: every plugin as a file, 64 names (kn_off_store) */
/* L1MAKE (op1-stereo, docs/stereo/l1-dump.md): u8 action -> u8 state, u8 why, u32 bytes written, u32 the dump's size.
 * START only sets the request flag (du_fs.dump_ask), so the reply comes back at once; the main loop writes the file.
 * A refused START answers DU_E_FULL (no room) or DU_E_STATE (every other why), with the reason in why; DU_L1_RUNNING
 * says the dump is already under way, so a host that lost a START's reply polls instead of starting again. STATUS
 * answers DU_OK with the state, except DU_E_FORMAT on a core without the command (as any action does, and as a
 * payload that is not the one action byte does): a host polls it until the state leaves DU_L1_BUSY, then reads the
 * file with L1DUMP. */
/* STATS (op1-stereo, docs/stereo/stereo-pairs.md "Reading the counters"): u8 group -> u32 count, then count u32
 * little-endian words, in a wide reply like LIST's. Read-only: it reads counters the firmware already keeps and
 * changes nothing on the OP-1, so it is safe to poll while the unit plays or records. DU_E_FORMAT on a core without
 * the command, on a group it does not know or cannot fit in DU_STATS_MAX words, and on a payload that is not the
 * one group byte. */
#define DU_STATS_MAX  16                                        /* words per group (a 70-byte message at 12) */
enum { DU_STATS_REC = 0 };                                      /* group: kennel/kn_rec.c + tape/tm.c (KN_REC_STATS_N) */
_Static_assert(4 * DU_STATS_MAX <= DU_INV_CHUNK, "a full STATS reply's words must fit a wide reply's chunk");
_Static_assert(DU_SYSEX_HDR + 3 + (1 + 4 + 4 * DU_STATS_MAX + 6) / 7 * 8 + 1 <= DU_USB_MAX_MSG,
               "a full STATS reply must fit the OP-1's USB-MIDI input");
enum { DU_L1_STATUS = 0, DU_L1_START = 1 };                     /* action */
enum { DU_L1_IDLE = 0, DU_L1_BUSY = 1, DU_L1_SAVED = 2, DU_L1_FAILED = 3 };   /* state: none asked for since boot,
                                                                 * being written, the file is there, the last one failed */
enum { DU_L1_NONE = 0, DU_L1_TAPE = 1, DU_L1_DISK = 2,          /* why: the tape runs or the album records, disk mode */
       DU_L1_FULL = 3, DU_L1_IO = 4, DU_L1_RUNNING = 5 };       /* under 8 MiB free, a write failed, one is being written */
enum { DU_REPLY = 0x40 };                   /* reply: cmd | 0x40, seq, status, payload */
enum { DU_OK = 0, DU_E_FORMAT = 1, DU_E_STATE = 2, DU_E_PATH = 3, DU_E_SIZE = 4, DU_E_OFFSET = 5, DU_E_CRC = 6,
       DU_E_IO = 7, DU_E_FULL = 8, DU_WAIT_KEY = 9 };

uint32_t du_crc32(uint32_t crc, const uint8_t *p, uint32_t n);    /* crc = 0 to start (zlib CRC-32) */
int du_pack7(const uint8_t *in, int n, uint8_t *out);             /* 7 bytes -> 8 (MSBs first); returns length */
int du_unpack7(const uint8_t *in, int n, uint8_t *out);           /* inverse; -1 if a byte has bit 7 set */
/* build a message (host / replies); returns its length or -1 if it would exceed DU_MAX_MSG */
int du_build(uint8_t *msg, int cmd, int seq, const uint8_t *payload, int n);
int du_path_ok(const char *path);                                 /* allow-list: OP1_vdk.ldr(.knp), content/..., plugins/<file>.knl|.op1p, presets/, user/dx/ (below); never te-boot */
int du_plugin_path(const char *path);                             /* content/ or plugins/ <file>.knl|.op1p (DELETE) */
/* User presets (kennel/kn_presets.c imports them at the next boot, docs/inventory.md "Presets"):
 * presets/<synth|drum>/<folder>/<name>.aif is a preset to add or replace (an OP-1 patch AIFF, as on the disk),
 * presets/<kind>/<folder>/<name>.del its removal (staged by DELETE of the .aif path, never sent).
 * folder 1..DU_PRESET_FOLDER and name 1..DU_PRESET_NAME characters of a-z 0-9 space _ - (R246's text entry
 * charset), no space at either end, folder not "user" (the slot snapshots on the disk). del_ok: accept .del too.
 * Returns 1 synth, 2 drum, 0 not a preset path. */
#define DU_PRESET_FOLDER 24
#define DU_PRESET_NAME   32
#define DU_PRESET_MAX    (1100u * 1024u)    /* bytes of one preset file (a 12 s drum kit is 1,058,400 + header) */
int du_preset_path(const char *path, int del_ok);
/* DX voice banks (the bridged dx reads the .syx files in /yaffs2/mod/dx): user/dx/<name>.syx on the wire,
 * name 1..DU_DX_NAME characters of a-z 0-9 _ - (the engine's bank name: 13 characters, folded to lower case, so the
 * lane takes lower case only and two names never fold together). BEGIN takes a 32-voice dump (DU_DX_BANK bytes) or a
 * single voice (DU_DX_VOICE) only; DELETE of the path removes it. Both are applied at the restart like any file (the
 * apply writes it to /yaffs2/mod/dx/<name>.syx, du_fw.c dest()). Returns 1 for such a path, else 0. */
#define DU_DX_NAME  13
#define DU_DX_BANK  4104u                   /* F0 43 0n 09 20 00, 4096 bytes, checksum, F7 */
#define DU_DX_VOICE 163u                    /* F0 43 0n 00 01 1B, 155 bytes, checksum, F7 */
int du_dx_path(const char *path);
/* content/<file>.knp (a content patch): 1, and the target content/<file> into target (DU_MAX_PATH) if not 0.
 * The target must pass du_path_ok and not end in .knp itself. */
int du_content_patch(const char *path, char *target);

/* ---- device side session ---- */
#define DU_MAX_FILES 128                    /* = kn_boot.c MAX_FILES: a full update of an all-files build */
#define DU_MAX_PATH  96
typedef struct {                            /* file system callbacks (firmware: YAFFS2) */
    int (*open_w)(void *ctx, const char *path);                   /* create / truncate; 0 ok */
    int (*write)(void *ctx, const uint8_t *p, uint32_t n);         /* append to the open file; 0 ok */
    int (*close)(void *ctx);
    int (*remove)(void *ctx, const char *path);
    int (*key_pressed)(void *ctx);                                /* the user confirmed the commit on the device */
    void (*reboot)(void *ctx);
    void *ctx;
    /* inventory (kennel; 0 = not supported: HELLO says so, the commands answer "format") */
    int (*inv_read)(void *ctx, uint32_t off, uint8_t *out, int cap, uint32_t *total);   /* inventory text; bytes copied */
    int (*off_get)(void *ctx, int at_boot, char *out, int cap);  /* "kennel.off": stored (0) / in effect (1); length */
    int (*off_set)(void *ctx, const char *names);                /* store "kennel.off" (next boot); 0 ok */
    /* core patches (0 = not supported): CRC-32 of the file's bytes off..off+len continued from crc_in, and its size;
     * returns the bytes read (0 past the end) or -1 */
    int (*stat_crc)(void *ctx, const char *path, uint32_t off, uint32_t len, uint32_t crc_in, uint32_t *size,
                    uint32_t *crc);
    int content_patch;                      /* 1: the apply phase builds content/<file>.knp patches (HELLO capability 8 = bit 3, STAT on
                                             * content/ paths); needs stat_crc */
    int presets;                            /* 1: presets/ paths and their DELETE (HELLO capability 16); the boot imports them */
    /* live presets (0 = not supported; HELLO capability 32 needs both, and presets):
     * preset_start: DU_PRESET_QUEUE was just written for the staged presets; import them (main loop, one per pass)
     * and return the apply's number (> 0), or 0 if it can't start. preset_busy: 1 while a queue is being imported (the
     * stage files are its data: BEGIN, DELETE, ABORT, COMMIT, RESTART and PRESET_APPLY answer 2, state).
     * preset_list: PRESET_LIST's payload after the status byte for (what, from) into out (cap bytes); its length, or
     * -1 (format). */
    int (*preset_start)(void *ctx);
    int (*preset_busy)(void *ctx);
    int (*preset_list)(void *ctx, int what, uint32_t from, uint8_t *out, int cap);
    int dx_banks;                           /* 1: user/dx/ paths and their DELETE (HELLO capability 64; needs inv_read) */
    /* L1DUMP (op1-stereo, docs/stereo/l1-dump.md; 0 = not supported: format): u32 offset -> u32 total, up to
     * DU_INV_CHUNK bytes of the one dump file (kennel/kn_l1dump.h kn_l1dump_read). No HELLO bit: byte 4 is full. */
    int (*dump_read)(void *ctx, uint32_t off, uint8_t *out, int cap, uint32_t *total);
    /* L1MAKE (op1-stereo; 0 = not supported: format). dump_ask: ask for a dump, DU_L1_NONE if it will start, else the
     * why that refused it; it sets a flag and nothing else, so it writes nothing to the flash. dump_state: the state,
     * with the last why, the bytes written and the dump's full size. Both run on the main loop, in the same pass as
     * the dump itself (kennel/kn_l1dump.h kn_l1dump_ask, kn_l1dump_state). */
    int (*dump_ask)(void *ctx);
    int (*dump_state)(void *ctx, int *why, uint32_t *done, uint32_t *total);
    /* STATS (op1-stereo; 0 = not supported: format): group's counters into out (cap words); the word count, or -1
     * for a group it does not know. Reads only (kennel/kn_rec.h kn_rec_stats). */
    int (*stats_read)(void *ctx, int group, uint32_t *out, int cap);
} du_fs;
typedef struct {
    char path[DU_MAX_PATH];
    uint32_t size, crc;
} du_file;
typedef struct {
    const du_fs *fs;
    int open;                               /* a file is being received */
    uint32_t written, crc;                  /* of the open file */
    int n;                                  /* files completed (staged) */
    du_file f[DU_MAX_FILES + 1];
    int off_have;                           /* OFF_SET: bytes received so far */
    int asking, restart_cancel;             /* RESTART: the prompt is up; T2 pressed on it */
    int end_last;                           /* the last END's status while END is the latest command, else -1:
                                               a resent END (its reply lost or late) gets the same answer */
    char off_buf[DU_OFF_MAX + 1];
} du_session;
#define DU_STAGE_DIR  "/yaffs2/op1r_stage"
#define DU_MANIFEST   "/yaffs2/op1r_stage/manifest"

void du_init(du_session *s, const du_fs *fs);
void du_abort(du_session *s);                                     /* drop the session + whole staging dir */
/* one received SysEx message (with F0 / F7); writes the reply into rep, returns its length (0: not ours) */
int du_handle(du_session *s, const uint8_t *msg, int n, uint8_t *rep);
/* manifest text for the staged files (written on COMMIT); parse: 0 ok, files into f[], count into *n */
int du_manifest_write(const du_session *s, char *out, int cap);
int du_manifest_parse(const char *text, du_file *f, int *n);
void du_stage_name(int i, char *out);                             /* /yaffs2/op1r_stage/fNNN */
void du_result_name(int i, char *out);                            /* /yaffs2/op1r_stage/rNNN: a content patch's result */

/* ---- core patches (docs/sysex-update.md "Core patches"; tools/firmware/runtime.py core_patch makes them) ----
 * "KNP1", u32 base size, base CRC, result size, result CRC, record count; records 'C' u32 base offset, u32 length
 * (copy from the OP-1's own OP1_vdk.ldr) or 'L' u32 length + bytes (literal). The same script patches a content file
 * (content/<file>.knp: the base is the OP-1's /yaffs2/content/<file>). */
typedef struct { uint32_t base_size, base_crc, size, crc, n; } du_patch_hdr;
int du_patch_header(const uint8_t *s, uint32_t n, du_patch_hdr *h);   /* 0 ok */
/* builds the result into out (h.size bytes) reading the base through read(ctx, off, dst, len) (0 ok); checks every
 * record's bounds, the total and the result CRC (the base's own CRC is the caller's: it streams the file). 0 ok. */
int du_patch_apply(const uint8_t *s, uint32_t n, int (*read)(void *ctx, uint32_t off, uint8_t *dst, uint32_t len),
                   void *ctx, uint8_t *out);

/* ---- guarded boot-area flasher ---- */
#define DU_BLOCK        0x20000             /* 128 KB per boot block (64 x 2 KB pages) */
#define DU_FIRST_BLOCK  4                   /* main firmware starts here; 0..3 = te-boot, NEVER touched */
#define DU_LAST_BLOCK   131                 /* last block of the boot area (YAFFS2 from 132) */
typedef struct {                            /* NAND callbacks, physical block numbers (firmware: nand.cpp) */
    int (*is_bad)(void *ctx, int block);                          /* factory / runtime bad block */
    int (*erase)(void *ctx, int block);                           /* 0 ok */
    int (*write)(void *ctx, int block, const uint8_t *data);       /* one 128 KB block; 0 ok */
    int (*read)(void *ctx, int block, uint8_t *data);              /* 0 ok */
    void *ctx;
} du_nand;
int du_guard(int block);                    /* 1 if block may be touched (DU_FIRST_BLOCK..DU_LAST_BLOCK) */
int du_ldr_ok(const uint8_t *ldr, uint32_t size);                 /* every LDR block header valid, chain ends at size */
typedef struct { uint32_t addr, count, crc; } du_fp;              /* a block that must be present unchanged */
extern const du_fp du_r246_fp[];                                  /* encrypted R246 OP1_vdk blocks no build changes */
extern const int du_r246_fp_n;
int du_ldr_has(const uint8_t *ldr, uint32_t size, const du_fp *fp, int n);   /* 1 if all n blocks are in ldr */
enum { DU_F_OK = 0, DU_F_BADLDR = 1, DU_F_NOSPACE = 2, DU_F_GUARD = 3, DU_F_ERASE = 4, DU_F_WRITE = 5, DU_F_VERIFY = 6,
       DU_F_NOTOP1 = 7 };
/* all image checks, done before anything is changed: DU_F_OK, DU_F_BADLDR (structure / size) or DU_F_NOTOP1 (not an
 * OP1_vdk.ldr built from R246: te-boot, another OS, another device's firmware) */
int du_ldr_check(const uint8_t *ldr, uint32_t size, const du_fp *fp, int n);
int du_blocks_needed(uint32_t size);                              /* data blocks + one 0xFF end block if the last is full */
/* host model of the flasher (tests): ldr into the boot area from block 4, skipping bad blocks; buf: 128 KB scratch.
 * Checks the image and plans the blocks before touching. The firmware (du_fw.c) has to erase 4..131 with the stock
 * routine first (it marks failing blocks bad), so it checks the image before the erase and the plan right after it. */
int du_flash_ldr(const du_nand *nand, const uint8_t *ldr, uint32_t size, uint8_t *buf, const du_fp *fp, int n);
#endif
