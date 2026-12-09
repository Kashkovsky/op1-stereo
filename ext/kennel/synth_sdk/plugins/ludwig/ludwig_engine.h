/* ludwig_engine.h: what ludwig.c shares with ludwig_view.c (the screen's side): the voices, read only there.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef LUDWIG_ENGINE_H
#define LUDWIG_ENGINE_H
#include "ludwig_voice.h"
typedef struct { ld_voice_t v; uint8_t live, gate, done, pad; } ld_slot_t;
extern ld_slot_t ld_v[6];
/* ludwig_view.c, called by the audio thread */
void ld_view_start(int vi, int midi, int vel);
void ld_view_off(int vi);
void ld_view_knobs(const int16_t *params);
#endif
