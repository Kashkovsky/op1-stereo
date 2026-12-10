/* L1 dump (op1-stereo, docs/stereo/l1-dump.md): a diagnostic that copies R246's decrypted L1 code from the running OP-1
 * into one file, so the tape record routine in L1 can be read. Nothing runs unless a host asks for it over USB
 * (devupd/du.h, the L1MAKE command); the main loop does the writing.
 *
 * The file, little-endian:
 *   0   "KNL1DUMP"
 *   8   u32 format version (1)
 *   12  u32 section count n (2)
 *   16  u32 notes: kn_l1rt state (kn_l1rt.c) | kn_dec state << 8 (kn_dec.c) | STEFAN on << 16 (tape/tm.c tm_on)
 *   20  n x { u32 address, u32 length, u32 CRC-32 of the section's bytes }
 *   20 + 12n  u32 CRC-32 of the header bytes before it
 *   then each section's bytes, in order
 * CRC-32 is zlib's (devupd/du.c du_crc32). The header is written last: a dump cut short has no magic.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef KN_L1DUMP_H
#define KN_L1DUMP_H
#include <stdint.h>

#define KN_L1DUMP_PATH    "/yaffs2/user/kn_l1dump.bin"
#define KN_L1DUMP_VERSION 1u
#define KN_L1DUMP_HDR     48u                   /* 24 + 12 x 2 sections */

/* Both of these run on the main loop only (devupd/du_fw.c du_service, the same pass as kn_l1dump_service below), so
 * neither races the dump it reports on.
 * The devupd L1MAKE command (du.h "L1MAKE"): ask for a dump. DU_L1_NONE if the main loop will start one, else the
 * DU_L1_* why that refused it. It sets a flag and toasts; it writes nothing to the flash. */
int kn_l1dump_ask(void);
/* the same command's status action: the dump's state (DU_L1_IDLE / BUSY / SAVED / FAILED), the last why in *why, the
 * bytes written so far in *done and the finished file's size in *total */
int kn_l1dump_state(int *why, uint32_t *done, uint32_t *total);
/* main loop (kn_core_service): a requested dump, one chunk a pass */
void kn_l1dump_service(void);
/* the devupd L1DUMP command (devupd/du_fw.c): up to cap bytes of the dump file from off, its size in *total; the bytes
 * copied, or -1 (no file, off past the end, a dump being written) */
int kn_l1dump_read(uint32_t off, uint8_t *out, int cap, uint32_t *total);
#endif
