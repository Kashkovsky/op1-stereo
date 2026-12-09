/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware
 * permission; Maiko #250 port authorized by the project maintainer. See plugins/warble/README.md. */
#include "op1_plugin.h"
#include "warble_dsp.h"
/* Scratch is owned by the active effect at each position. State+two2048-sample
 * delay lines use <9KiB of the176460-byte area. No allocation or shared voice. */
volatile uint32_t warble_blocks[3];
static wb_state *state(int pos) { return (wb_state *)op1_fx_scratch(pos); }
/* L1 pool (op1_l1.h): the 257-entry sine table (514 B, read 4x per sample) in the position's FX partition while this
 * instance holds it, copied in when the partition is new to it; else the SDRAM copy. Same values, same output.
 * The delay lines stay in scratch: they persist across blocks. Owner = a line of Warble's own per position, never the
 * scratch: every FX at a position shares that buffer, so another FX with the same owner would skip its copy. */
static uint8_t wb_owner[3];
static const int16_t *sin_place(int pos,const wb_state *s) {
#if defined(__bfin__)
 int fresh;const int16_t *src=wb_sin_table();(void)s;
 int16_t *t=op1_l1_claim(op1_l1_fx_part(pos),&wb_owner[(unsigned)pos<3u?pos:0],257*sizeof(int16_t),&fresh);
 if(!t)return src;
 if(fresh)for(int i=0;i<257;i++)t[i]=src[i];
 return t;
#else
 (void)pos;(void)s;return wb_sin_table();
#endif
}
static void init(int pos) { wb_state *s=state(pos);if(s)wb_init(s); }
static void render_stereo(int pos,int16_t *l,int16_t *r,const int16_t *p) {
 wb_state *s=state(pos);if(!s)return;int32_t q[4];
 for(int i=0;i<4;i++)q[i]=op1_fx_param_q15(p,i);
 wb_process_tab(s,l,r,q,sin_place(pos,s));warble_blocks[pos%3]++;
}
static void render(int pos,int16_t *b,const int16_t *p) { render_stereo(pos,b,0,p); }
const op1_fx_stereo_t FX_warble={{init,render,{0,0,0,0}},render_stereo};
