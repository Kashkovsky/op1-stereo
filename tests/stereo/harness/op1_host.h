/* Host (OP1_HOST) stand-ins for the firmware addresses op1_plugin.h reads, just enough for the stereo tape tests
 * (usbtrack_stereo_test.c, tape_width_test.c, slot_stereo_test.c). op1_plugin.h includes it as "harness/op1_host.h"; the hundekraft
 * source release does not ship its own, so these tests build with -I tests/stereo. Not a model of the firmware.
 * Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef OP1_HOST_H
#define OP1_HOST_H
#include <stdint.h>

extern int16_t host_sine[8192];
extern int16_t host_voice_vel[6];
extern uint8_t host_voice_mem[6 * 0x24];
#define OP1_SINE_TABLE   ((const int16_t *)host_sine)
#define OP1_VOICE_BASE   ((uintptr_t)host_voice_mem)
#define OP1_VOICE_VEL    ((const volatile int16_t *)host_voice_vel)
#define op1_node_set_transform(node, m9) ((void)(node), (void)(m9))
void host_raster_line(void *r, const void *p0, const void *p1, int32_t w_q10, const uint8_t *rgba);   /* the test's */
#define op1_raster_line(r, p0, p1, w_q10, rgba) host_raster_line((r), (p0), (p1), (w_q10), (rgba))
/* FX plugins (slot_stereo_test.c): each position's scratch, and the knob words taken as 0..32767 as they are */
extern uint8_t host_fx_scratch[3][176460];
static inline void *op1_fx_scratch(int pos) { return host_fx_scratch[pos % 3]; }
static inline int32_t op1_fx_param_q15(const int16_t *p, int i) { return p[i] < 0 ? 0 : p[i]; }
#endif
