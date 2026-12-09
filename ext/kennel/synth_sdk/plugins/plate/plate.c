/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware
 * permission; project-maintainer-authorized Maiko #250 port (CLASSIC) and the ported new plate. See README.md. */
#include "op1_plugin.h"
#include "plate_dsp.h"
#include "newplate_dsp.h"
#include "plate.h"
/* The position's scratch holds one mode's state at a time: CLASSIC (plate_dsp.c, the ring twice over) or the new plate
 * (newplate_dsp.c: its instance and the two rings; its working set lives in the L1 pool or in work[] below). */
typedef struct { np_state s; int16_t buf[NP_RING]; int16_t ring[NP_RING2]; } np_mem;
typedef union { plate_state classic; np_mem np; } plate_mem;
_Static_assert(sizeof(plate_mem)<=OP1_FX_SCRATCH_BYTES,"Plate scratch overflow");
volatile uint32_t plate_blocks[3];
volatile int32_t plate_peak[3];
static plate_mem *mem(int p){return (plate_mem *)op1_fx_scratch(p);}
/* the new plate's working set per position (op1_l1_claim_state's home: the plugin's own, never the shared scratch) */
static np_fast work[3];
static uint8_t mode[3];                        /* 0: none yet (a select or a switch is due), 1 CLASSIC, 2 the new plate */
#ifdef FX_SPREAD_INIT                 /* CLASSIC's ring cleared per block, dry meanwhile (fx_spread.h; off by default) */
#include "fx_spread.h"
static fx_spread_t spread[3];
#endif
/* A switch to CLASSIC (the white push) clears CLASSIC's ring SWITCH_WORDS words a call with the input passed dry
   meanwhile (41 calls, 60 ms), as Father's switch does: the whole 166 KB in one call is a select's cost (today's,
   unchanged), too much for a push, or for a word that changes every block. */
#define SWITCH_WORDS 1024u
static struct { uint32_t *p; uint32_t left; } clearing[3];
static void init(int p){mode[p%3]=0;clearing[p%3].left=0;}
static void classic_start(int p,plate_state *s){
#ifdef FX_SPREAD_INIT
 plate_init_fields(s);fx_spread_start(&spread[p%3],s->ring,PLATE_RING);
#else
 (void)p;plate_init(s);
#endif
}
static void classic(int p,plate_state *s,int16_t *l,int16_t *r,const int16_t *params){
 int32_t q[4];
#ifdef FX_SPREAD_INIT
 if(fx_spread_step(&spread[p%3]))return;
#endif
 for(int i=0;i<4;i++)q[i]=op1_fx_param_q15(params,i);
 plate_process(s,l,r,q);plate_peak[p]=s->peak;plate_blocks[p]++;
}
static void newplate(int p,np_mem *m,int16_t *l,int16_t *r,const int16_t *params,int start){
#ifdef __bfin__
 int fresh;                                   /* the core copies work[] in and out of L1 itself (op1_l1.h) */
 np_fast *f=(np_fast *)op1_l1_claim_state(op1_l1_fx_part(p),&work[p%3],sizeof(np_fast),sizeof(np_fast),&fresh);
#else
 np_fast *f=0;
#endif
 m->s.buf=m->buf;m->s.ring=m->ring;m->s.f=f?f:&work[p%3];
 if(start)np_init(&m->s);
 int16_t par[NP_PARS];plate_np_words(params,par);
#ifdef __bfin__
 /* newplate_kern.S walks I0..I2 with no circular buffer: L0..L3 are 0 for the block, the caller's come back after */
 uint32_t l0,l1,l2,l3;
 __asm__ volatile("%0 = L0;\n\t%1 = L1;\n\t%2 = L2;\n\t%3 = L3;\n\tL0 = 0;\n\tL1 = 0;\n\tL2 = 0;\n\tL3 = 0;"
                  :"=d"(l0),"=d"(l1),"=d"(l2),"=d"(l3));
 np_process(&m->s,l,r,par);
 __asm__ volatile("L0 = %0;\n\tL1 = %1;\n\tL2 = %2;\n\tL3 = %3;"::"d"(l0),"d"(l1),"d"(l2),"d"(l3));
#else
 np_process(&m->s,l,r,par);
#endif
 int32_t pk=0;                               /* the screen's ripples: the output's peak (CLASSIC gives its wet's) */
 for(int i=0;i<64;i++){int32_t v=l[i]<0?-l[i]:l[i];if(v>pk)pk=v;}
 plate_peak[p]=pk;plate_blocks[p]++;
}
/* Word 7 bit 7 picks the mode (plate.h): a select (init) or a change of it starts that mode's state afresh, as a
   select does; the two modes keep different things in the scratch. */
static void stereo(int p,int16_t *l,int16_t *r,const int16_t *params){
 plate_mem *m=mem(p);if(!m)return;
 const int want=plate_is_classic(params)?1:2,start=mode[p%3]!=want,switched=start&&mode[p%3]!=0;
 mode[p%3]=(uint8_t)want;
 if(want==1){
  if(switched){                               /* a switch: the ring cleared over the next calls, dry meanwhile */
   plate_init_fields(&m->classic);clearing[p%3].p=(uint32_t *)(void *)m->classic.ring;clearing[p%3].left=PLATE_RING;
  }else if(start)classic_start(p,&m->classic);
  if(clearing[p%3].left){
   uint32_t n=clearing[p%3].left<SWITCH_WORDS?clearing[p%3].left:SWITCH_WORDS,*w=clearing[p%3].p;
   for(uint32_t i=0;i<n;i++)w[i]=0;
   clearing[p%3].p=w+n;clearing[p%3].left-=n;return;
  }
  classic(p,&m->classic,l,r,params);
 }else{clearing[p%3].left=0;newplate(p,&m->np,l,r,params,start);}
}
static void mono(int p,int16_t *b,const int16_t *q){stereo(p,b,0,q);}
const op1_fx_stereo_t FX_plate={{init,mono,{0,0,0,0}},stereo};
