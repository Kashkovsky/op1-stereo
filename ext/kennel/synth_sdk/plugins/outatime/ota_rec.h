/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
/* outatime's engine record (op1_plugin.h op1_engine_record, 2026-11-11): value 0 is the drive's shape, Shift + red
 * (op1_engine_shift_record, 4 steps): 0 warm, 1 hard, 2 tube, 3 fold. No record (a sound from before, a fresh pick, old
 * firmware) and any other value read as warm, so every released sound plays as before. outatime.c reads it a block,
 * outatime_screen.c shows it while Shift is held, harness/ota_shape_test.c checks it. */
#ifndef OTA_REC_H
#define OTA_REC_H
#include "ota_dsp.h"

#define OTA_REC_NAME  "outatime"         /* plugin.json "name": the records' owner */
#define OTA_REC_SHAPE 0                  /* the record's value: the drive's shape */

static inline int ota_rec_shape(const int16_t *rec)
{
    const int s = rec ? rec[OTA_REC_SHAPE] : OTA_WARM;
    return s >= OTA_WARM && s < OTA_SHAPES ? s : OTA_WARM;
}
#endif
