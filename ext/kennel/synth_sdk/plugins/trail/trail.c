/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with OP-1 firmware permission. */
#include "../../op1_feature_seq.h"
#include "../../op1_synth.h"
#include "../../seq/seq_text.h"
#include "../../seq/seq_panel.h"
#include "trail_model.h"
static trail_state bank[2];
static uint8_t page[2],loaded;
static int accum[2][4];
static uint32_t keys_down; /* keyboard keys physically down (input()): ANSWER waits until they are all up */
static sq_store_t store;
#ifdef OP1_HOST /* harness/trail_fc_test.c: R246's bank, Shift and keyboard octaves as host data */
extern int32_t host_bank,host_drum_oct,host_synth_oct;extern uint8_t host_shift;
#define MODE() (host_bank==1)
#define SHIFT() (host_shift)
#define OCTAVE(m) ((m)?host_drum_oct:host_synth_oct)
#else
#define MODE() (*(volatile int *)0x01DE4C40==1)
#define SHIFT() (*(volatile uint8_t *)0x01DD7F78)
/* keyboard octave of the mode's current slot (synth 0x01DFE4E0 / drum 0x01DFE500 per slot) */
#define OCTAVE(m) (((const int *)((m)?0x01DFE500:0x01DFE4E0))[*(volatile int *)((m)?0xFF8016D8:0xFF8016D4)&7])
#endif
static int clamp(int x,int lo,int hi){return x<lo?lo:x>hi?hi:x;}
int trail_note_on(int mode,int note,int key,int vel){return op1_seq_note_on_quantized(mode,note,key,vel);}
void trail_note_off(int id){op1_seq_note_off(id);}
static void dirty(void){sq_store_dirty(&store);}
static int serialize(int m,char *out,int n){int v[TRAIL_WORDS];return sq_join(out,n,v,trail_serialize(&bank[m],v,TRAIL_WORDS));}
static int parse(int m,const char *text,int len){int v[TRAIL_WORDS];int n=sq_split(text,len,v,TRAIL_WORDS);return trail_parse(&bank[m],v,n);}
static char sql[680];
static sq_store_t store={.name="trailseq",.ser=serialize,.parse=parse,.sql=sql,.cap=sizeof sql,.maxlen=520};
static void initialize(void){if(loaded)return;trail_init(&bank[0]);trail_init(&bank[1]);loaded=1;sq_store_load(&store);}
static void turn(int m,int knob,int delta,int shift){
 if((unsigned)m>1||(unsigned)knob>3)return;
 initialize();trail_state *s=&bank[m];trail_config *c=&s->cfg;
 int *a=&accum[m][knob];*a+=delta;int d=*a/1024;*a-=d*1024;if(!d)return;
 if(!shift&&page[m]&&knob<2&&c->follow){int32_t h[4];if(op1_harmony_context(h)){op1_toast("use local to edit");return;}}
 trail_config before;for(unsigned i=0;i<sizeof before;i++)((uint8_t *)&before)[i]=((const uint8_t *)c)[i];
 if(shift){ /* the Shift page, as Composer's: KEY FROM, SWING, GATE (TUNE's Gate), STEPS */
  if(knob==0)c->follow=d>0;
  else if(knob==1)c->swing=(uint8_t)clamp(c->swing+d,50,75);
  else if(knob==2)c->gate=(uint8_t)clamp(c->gate+d*5,5,100);
  else{int n=c->length==8?0:c->length==16?1:2;c->length=(uint8_t)(8<<clamp(n+d,0,2));if(s->step>=c->length)trail_restart(s);}
 }else if(!page[m]){
  if(knob==0){int v=clamp(c->rate+d,0,7);if(v!=c->rate){c->rate=v;trail_restart(s);}}
  if(knob==1)c->density=clamp(c->density+d*5,0,100);
  if(knob==2){int v=clamp(c->character+d*5,0,100);if(v!=c->character){c->character=v;trail_remake(s);}}
  if(knob==3)c->evolution=clamp(c->evolution+d*5,0,100);
 }else{
  if(knob==0)c->root=(uint8_t)((c->root+d%12+12)%12);
  if(knob==1){int v=clamp(c->scale+d,0,TRAIL_SCALES-1);if(v!=c->scale){c->scale=v;trail_remake(s);}}
  if(knob==2){int v=clamp(c->range+d,1,3);if(v!=c->range){c->range=v;trail_remake(s);}}
  if(knob==3)c->gate=clamp(c->gate+d*5,5,100);
 }
 int changed=0;for(unsigned i=0;i<sizeof before;i++)if(((const uint8_t *)&before)[i]!=((const uint8_t *)c)[i])changed=1;
 /* one undo step a turn burst: the snapshot before the first detent stays while the same knob goes on turning */
 int ctl=1+knob+(shift?8:page[m]?4:0);
 if(changed){if(!s->undo_valid||s->undo_ctl!=ctl)for(unsigned i=0;i<sizeof before;i++)((uint8_t *)&s->undo)[i]=((const uint8_t *)&before)[i];s->undo_valid=1;s->undo_ctl=(uint8_t)ctl;s->changed=1;}
}
static void press(int m,int knob,int shift){
 if((unsigned)m>1||(unsigned)knob>3)return;
 initialize();trail_state *s=&bank[m];
 if(shift){ /* LOCK (evolution stops), a new rhythm for the same notes, develop now, ANSWER on/off */
  if(knob==0){s->cfg.frozen^=1;s->changed=1;}
  if(knob==1)trail_new_rhythm(s);
  if(knob==2)trail_evolve(s);
  if(knob==3)trail_set_answer(s,!s->cfg.answer);
  return;
 }
 if(knob==0)page[m]^=1;
 if(knob==1)trail_new(s);
 if(knob==2)trail_new_notes(s);
 if(knob==3){trail_undo(s);trail_restart(s);}
}
static int down(void *self,int key){
 uint32_t caller=OP1_SEQ_CALLER(); /* keyboard or USB MIDI */
 (void)self;if((unsigned)key>=24)return 0;int m=MODE();initialize();
 /* ANSWER: the key sounds as usual (not consumed, so no key_up comes: input() tracks the keyboard) and is the call */
 if(bank[m].cfg.answer){trail_call(&bank[m],key,op1_seq_key_note(m,key,OCTAVE(m),caller));return 0;}
 trail_key(&bank[m],key,op1_seq_key_note(m,key,OCTAVE(m),caller),1,SHIFT());return 1;
}
static int up(void *self,int key){(void)self;for(int m=0;m<2;m++)if(bank[m].held&(1u<<(key&31)))trail_key(&bank[m],key,0,0,SHIFT());return 1;}
static int nop(void *self){(void)self;return 0;}
/* STOP and disk mode: both parts stop. */
static void halt(void){trail_stop(&bank[0]);trail_stop(&bank[1]);}
/* R246 calls the player's stop and reset on every synth <-> drum switch (traced natively) and on SEQ off. A latched
 * part only goes silent (notes off, latch kept, as oracle's), so it goes on when its mode / SEQ is back; a part
 * played by held keys stops, so no key state outlives a key_up R246 may not deliver (stop: both parts, reset: the
 * current mode's). */
static void quiet(trail_state *s){if(s->latched)trail_release(s);else trail_stop(s);}
static void stop(void *self){(void)self;quiet(&bank[0]);quiet(&bank[1]);}
static void reset(void *self){(void)self;quiet(&bank[MODE()]);}
static void tick(void *self,int counter){
 (void)self;(void)counter;int m=MODE();trail_state *s=&bank[m];int root=s->cfg.root;uint16_t mask=trail_masks[s->cfg.scale];
 if(s->cfg.follow){int32_t h[4];if(op1_harmony_context(h)){root=h[0];mask=(uint16_t)h[1];}}
 s->call_held=keys_down;
 trail_tick(s,m,root,mask);
}
/* uintptr_t: 32-bit words on the OP-1, host-sized in harness/trail_fc_test.c */
static const uintptr_t vt[16]={0,0,0,(uintptr_t)nop,0,(uintptr_t)down,0,(uintptr_t)up,0,(uintptr_t)reset,0,(uintptr_t)tick,0,(uintptr_t)nop,0,(uintptr_t)stop};
static struct {const uintptr_t *vt;uint32_t pad[7];} player={vt,{0}};
static void *get_player(void){initialize();return &player;}
static void midi_start(void){for(int m=0;m<2;m++)trail_restart(&bank[m]);}
/* KeyHandler key code -> keyboard index 0..23 (as latch.c's), -1 for other keys */
static int key_index(int code){
 static const int8_t idx[0x36]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,1,3,5,-1,-1,-1,-1,-1,-1,10,13,15,17,20,22,7,9,11,12,
  8,-1,-1,-1,-1,-1,-1,0,2,4,6,-1,-1,-1,-1,-1,14,16,18,19,21,23};
 return code>=0&&code<0x36?idx[code]:-1;
}
static int input(const op1_input *in){
 if(in->type!=OP1_IN_KEY)return 0;
 int i=key_index(in->code);if(i>=0){if(in->pressed)keys_down|=1u<<i;else keys_down&=~(1u<<i);}
 if(loaded&&in->pressed&&in->code==0x23)halt();return 0;
}
static void event(int id,int32_t arg){
 (void)arg;if(!loaded)return;
 /* Each mode's part keeps its play state across a synth <-> drum switch, like oracle's: R246 resets the voices
  * (NOTES_RESET: owned notes off, as before) and then ticks only the new mode's player, so a latched part pauses and goes on when its mode is
  * back (the player's stop / reset on the switch only silence). The synth slot belongs to the synth part only; disk
  * mode stops both. */
 if(id==OP1_EV_NOTES_RESET){trail_release(&bank[0]);trail_release(&bank[1]);}
 if(id==OP1_EV_MODE)trail_release(&bank[!MODE()]);
 if(id==OP1_EV_SLOT)trail_stop(&bank[0]);
 if(id==OP1_EV_DISK)halt();
 /* Only the main loop notifies the background saver; evolution never calls DB/saver from tick. */
 if(id==OP1_EV_SERVICE){int changed=0;for(int m=0;m<2;m++)if(bank[m].changed){bank[m].changed=0;changed=1;}if(changed)dirty();}
}
/* Screen (2026-11-17 redesign, seq/seq_panel.h, Composer's frame): header (TRAIL, PLAY / TUNE tabs or SHIFT, the play mark,
 * ANSWER / LOCK, the key source, the step count), the phrase (the current one white, a dot per step, hollow for rests,
 * the step playing red; the two takes before it fading behind, lower down), four footer columns. */
#define white sp_white
#define tdim sp_tdim
#define T_TITLE SP_T_TITLE
#define T_HEAD SP_T_HEAD
#define T_LABEL SP_T_HEAD
#define T_VALUE SP_T_VALUE
#define T_PUSH SP_T_HEAD
static int width(const char *s,int scale){return sp_width(s,scale);}
static void number(char *out,int value,const char *suffix){char *p=sq_num(out,(uint32_t)value,1);sq_cat(p,suffix);}
static void screen_init(void *scr){(void)scr;}
/* the takes each bank's screen has seen (drawing only, not saved): [0] the current phrase, [1] [2] the two before it */
typedef struct{uint8_t deg[TRAIL_STEPS],chance[TRAIL_STEPS],len,max,valid;}take_t;
static take_t takes[2][3];
static void take_copy(take_t *d,const take_t *s){for(unsigned i=0;i<sizeof *d;i++)((uint8_t *)d)[i]=((const uint8_t *)s)[i];}
static void takes_see(take_t *t,const trail_config *c,int max){
 take_t now;for(unsigned i=0;i<sizeof now;i++)((uint8_t *)&now)[i]=0;
 for(int i=0;i<TRAIL_STEPS;i++){now.deg[i]=c->phrase.degree[i];now.chance[i]=c->phrase.chance[i];}
 now.len=c->length;now.max=(uint8_t)max;now.valid=1;
 int same=t[0].valid;for(unsigned i=0;same&&i<sizeof now;i++)same=((const uint8_t *)&now)[i]==((const uint8_t *)&t[0])[i];
 if(same)return;
 if(t[0].valid){take_copy(&t[2],&t[1]);take_copy(&t[1],&t[0]);}
 take_copy(&t[0],&now);
}
/* a step's dot (Q10 units): a square of about 6 px, hollow (2 px ring) for a rest */
static void dot(void *r,int32_t x,int32_t y,int32_t h,int hollow,const uint8_t *c){
 sp_rectq(r,x-h,y-h,x+h,y+h,c);
 if(hollow)sp_rectq(r,x-h+1741,y-h+1741,x+h-1741,y+h-1741,sp_black);
}
static void phrase(void *r,const take_t *t,int k,int density,int now,int answer){
 static const uint8_t fade[2][4]={{120,128,124,255},{62,68,65,255}};
 const uint8_t *c=k?fade[k-1]:answer?sp_dim:white;
 int32_t px=0,py=0,h=k||t->len>16?2253:2867;
 int lo=255,hi=0;for(int i=0;i<t->len;i++){if(t->deg[i]<lo)lo=t->deg[i];if(t->deg[i]>hi)hi=t->deg[i];}
 if(hi-lo<6){lo-=(6-(hi-lo))/2;if(lo<0)lo=0;hi=lo+6;} /* the take's own span (at least 6 degrees) over 28 units, each earlier take 13 lower */
#define TY(i) (OP1_Q10(50+13*k)-((int32_t)t->deg[i]-lo)*OP1_Q10(28)/(hi-lo))
 for(int i=0;i<t->len;i++){
  int32_t x=OP1_Q10(7)+i*OP1_Q10(306)/(t->len-1),y=TY(i);
  if(i)sq_line(r,px,py,x,y,2048,c);
  px=x;py=y;
 }
 for(int i=0;i<t->len;i++){
  int32_t x=OP1_Q10(7)+i*OP1_Q10(306)/(t->len-1),y=TY(i);
  int rest=answer||t->chance[i]>=density;
  dot(r,x,y,h,rest&&!(k==0&&i==now),k==0&&i==now?sp_orange:c);
 }
#undef TY
}
/* A control that does nothing in the current state draws dim (its text kept, so nothing moves). ANSWER plays the call's
 * answer, not the phrase: DENSITY, EVOLVE, RANGE, STEPS and the phrase pushes (NEW, NOTES, RHYTHM, DEVELOP, LOCK) have
 * no effect; RATE, CHARACTER, SWING, GATE, ROOT, SCALE and KEY FROM shape the answer. */
static int knob_live(const trail_state *s,int sh,int pg,int i){
 if(!s->cfg.answer)return 1;
 return sh?i!=3:pg?i!=2:i==0||i==2;
}
static int push_live(const trail_state *s,int sh,int i){
 const trail_config *c=&s->cfg;
 if(sh){
  if(i==3)return 1;
  if(c->answer)return 0;
  if(i==0)return c->evolution>0;                  /* LOCK stops the loop-end development only */
  if(i==1)return c->density>0&&c->density<100;    /* every step plays (100) or none (0): a new rhythm is not heard */
  return 1;
 }
 if(i==1||i==2)return !c->answer;
 return i==3?trail_undo_live(s):1;
}
static void screen_update(void *scr,int dt){
 op1_screen_draw_cached(scr,dt,0);void *r=op1_raster();int m=MODE();trail_state *s=&bank[m];trail_config *c=&s->cfg;
 const char *roots[12]={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
 const char *scales[8]={"MAJOR","MINOR","DORIAN","MIXOLYD","LYDIAN","MAJ PENT","MIN PENT","CHROMATIC"};
 const char *rates[8]={"1/4","1/8","1/8T","1/16","1/16T","1/32","1/32T","1/64"};
 static const char *const tabs[2]={"PLAY","TUNE"};
 int follow=0;int32_t h[4];if(c->follow)follow=op1_harmony_context(h);
 int sh=SHIFT()!=0; /* Shift held: the Shift columns */
 int x=sp_header(r,"TRAIL",0,tabs,2,page[m],sh);
 sp_mark(r,x,s->running,s->latched);x+=16;
 if(c->answer){sp_text(r,x,SP_HEAD_Y,T_HEAD,"ANSWER",sp_orange);x+=width("ANSWER",T_HEAD)+5;}
 if(c->frozen){sp_text(r,x,SP_HEAD_Y,T_HEAD,"LOCK",sp_orange);x+=width("LOCK",T_HEAD)+5;}
 sp_text(r,x,SP_HEAD_Y,T_HEAD,c->follow?(follow?"FOLLOW":"FOLLOW LOCAL"):"LOCAL",white);
 char val[24];number(val,c->length," STEPS");sp_text(r,SP_RIGHT-width(val,T_HEAD),SP_HEAD_Y,T_HEAD,val,tdim);
 /* the phrase: earlier takes first (behind), then the current one */
 takes_see(takes[m],c,c->range*trail_degree_count(trail_masks[c->scale])-1);
 for(int k=2;k>=0;k--)if(takes[m][k].valid&&takes[m][k].len>1)phrase(r,&takes[m][k],k,c->density,s->started?s->step:-1,c->answer);
 const char *names[4]={"RATE","DENSITY","CHARACTER","EVOLVE"};
 const char *tune[4]={"ROOT","SCALE","RANGE","GATE"};
 const char *shl[4]={"KEY FROM","SWING","GATE","STEPS"},*shp[4]={"LOCK","RHYTHM","DEVELOP","ANSWER"};
 const char *pp[4]={"PAGE","NEW","NOTES","UNDO"};
 for(int i=0;i<4;i++){
  int kind=SP_BAR,pos=0,n=100;val[0]=0;
  if(sh){
   if(i==0){sq_cat(val,c->follow?"FOLLOW":"LOCAL");kind=SP_PIPS;pos=c->follow;n=2;}
   else if(i==1){number(val,c->swing,"%");pos=c->swing-50;n=25;}
   else if(i==2){number(val,c->gate,"%");pos=c->gate;}
   else{number(val,c->length,"");kind=SP_PIPS;pos=c->length==8?0:c->length==16?1:2;n=3;}
  }else if(!page[m]){
   if(i==0){sq_cat(val,rates[c->rate]);kind=SP_PIPS;pos=c->rate;n=8;}
   else{pos=i==1?c->density:i==2?c->character:c->evolution;number(val,pos,"%");}
  }else{
   if(i==0){pos=follow?h[0]:c->root;sq_cat(val,roots[pos%12]);kind=SP_PIPS;pos%=12;n=12;}
   else if(i==1){sq_cat(val,follow?"GLOBAL":scales[c->scale]);kind=follow?SP_NONE:SP_PIPS;pos=c->scale;n=8;}
   else if(i==2){number(val,c->range," OCT");kind=SP_PIPS;pos=c->range-1;n=3;}
   else{number(val,c->gate,"%");pos=c->gate;}
  }
  sp_column(r,i,sh?shl[i]:page[m]?tune[i]:names[i],val,kind,pos,n,knob_live(s,sh,page[m],i),sh?shp[i]:pp[i],push_live(s,sh,i));
 }
}
const op1_screen_t SCREEN_trail={screen_init,screen_update};
static const op1_seq_type_t type={.name="trail",.player=get_player,.svg="trail.svg",.screen=&SCREEN_trail,.press=press,.turn=turn,.midi_start=midi_start};
const op1_feature_t FEATURE_trail={.api=OP1_FEATURE_API,.priority=1000,.name="trail",.seq=&type,.input=input,.event=event};
