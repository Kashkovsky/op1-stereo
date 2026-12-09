/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with OP-1 firmware permission. */
#include "trail_model.h"
const uint8_t trail_rates[8]={96,48,32,24,16,12,8,6}; /* 96 ticks/beat */
const uint16_t trail_masks[8]={0xab5,0x5ad,0x6ad,0x6b5,0xad5,0x295,0x4a9,0xfff};
static uint32_t random32(uint32_t *r){*r=*r*1664525u+1013904223u;return *r;}
static int rnd(uint32_t *r,int n){return n<=1?0:(int)(((random32(r)>>16)*(uint32_t)n)>>16);} /* 0..n-1 */
static void copy(void *out,const void *in,unsigned n){for(unsigned i=0;i<n;i++)((uint8_t *)out)[i]=((const uint8_t *)in)[i];}
void trail_checkpoint(trail_state *s){copy(&s->undo,&s->cfg,sizeof s->cfg);s->undo_valid=1;s->undo_ctl=0;}
static int bound(int x,int lo,int hi){return x<lo?lo:x>hi?hi:x;}
static int absi(int x){return x<0?-x:x;}
static int reflect(int x,int max){if(max<=0)return 0;while(x<0||x>max){if(x<0)x=-x;if(x>max)x=2*max-x;}return x;}
int trail_degree_count(uint16_t mask){int n=0;for(int i=0;i<12;i++)n+=(mask>>i)&1;return n?n:12;}
static int top(const trail_config *c){return c->range*trail_degree_count(trail_masks[c->scale])-1;}

/* ---- CHARACTER: one calm <-> restless axis ----
 * Metric weight of a step by its place in a 16-step bar: downbeat, beat, 8th, 16th. Calm favours the strong
 * places; restless leans toward the off-beats. The weight becomes the step's threshold (low = plays more often),
 * with some jitter, so Density still thins the phrase as before. */
static int level(int i){return !(i&15)?0:!(i&3)?1:!(i&1)?2:3;}
static const uint8_t w_calm[4]={100,80,45,15},w_rest[4]={55,45,65,75};
static int threshold(uint32_t *r,int i,int c){int l=level(i);int w=(w_calm[l]*(100-c)+w_rest[l]*c)/100;return bound(100-w+rnd(r,31)-15,0,99);}
/* Calm: steps and repeated notes. Restless: leaps of up to four degrees (Motion's old leap range). */
static int interval(uint32_t *r,int c){
 if(rnd(r,100)<(100-c)/4)return 0;
 int leap=1+rnd(r,256)*c/6400;
 return rnd(r,2)?leap:-leap;
}
/* the nearest root (chord 0) or chord tone (chord 1: scale degrees 1/3/5; semitones 0/4/7 in chromatic) */
static int tone(int d,int n,int max,int chord){
 int best=0,bd=1000;
 for(int t=0;t<=max;t++){int k=t%n;int ok=k==0||(chord&&(n==12?(k==4||k==7):(k==2||k==4)));if(ok&&absi(t-d)<bd){bd=absi(t-d);best=t;}}
 return best;
}
/* Motif + development: a 4- or 8-step cell, then repetitions that are exact, sequenced (moved a step), inverted
 * or new (restless), with a few changed notes. Cadences: chord tones on step 4 and 12, the root on step 28
 * (the last beat of 8, 16 and 32 steps), stepwise into the last one when calm. Restless adds neighbour notes
 * before the beats (a semitone in chromatic). */
static void build(trail_phrase *p,uint32_t seed,int c,int n,int max){
 uint32_t r=seed;uint8_t *dg=p->degree,*ch=p->chance;
 int L=rnd(&r,2)?8:4;
 int starts[3]={0,2,4};if(n==12){starts[1]=4;starts[2]=7;}
 int d=starts[rnd(&r,3)];if(d>max)d=0;
 for(int j=0;j<L;j++){if(j)d=reflect(d+interval(&r,c),max);dg[j]=(uint8_t)d;ch[j]=(uint8_t)threshold(&r,j,c);}
 int shift=0;
 for(int k=1;k<32/L;k++){
  int base=k*L,v=rnd(&r,100),exact=(100-c)*6/10,mode;
  mode=v<exact?0:v<exact+25?1:v<exact+25+c/4?2:3;
  if(mode==1)shift+=rnd(&r,2)?1:-1;
  int prev=dg[base-1];
  for(int j=0;j<L;j++){
   int x=mode==2?2*dg[0]-dg[j]+shift:mode==3?prev+interval(&r,c):dg[j]+shift;
   if(rnd(&r,100)<c/3)x+=(rnd(&r,2)?1:-1)*(1+rnd(&r,2));
   x=reflect(x,max);dg[base+j]=(uint8_t)x;prev=x;
   ch[base+j]=(uint8_t)(rnd(&r,100)<c/2?threshold(&r,base+j,c):ch[j]);
  }
 }
 dg[4]=(uint8_t)tone(dg[3],n,max,1);dg[12]=(uint8_t)tone(dg[11],n,max,1);dg[28]=(uint8_t)tone(dg[27],n,max,0);
 if(rnd(&r,100)>=c&&absi(dg[27]-dg[28])>1)dg[27]=(uint8_t)reflect(dg[28]+(dg[27]>dg[28]?1:-1),max);
 for(int i=4;i<=28;i+=8)ch[i]=(uint8_t)(ch[i]*c/100);
 if(rnd(&r,100)>=c)for(int i=29;i<32;i++)ch[i]=(uint8_t)(85+rnd(&r,15)); /* a breath after the cadence */
 for(int i=4;i<32;i+=4)if(rnd(&r,100)<c*6/10){dg[i-1]=(uint8_t)reflect(dg[i]+(rnd(&r,2)?1:-1),max);ch[i-1]=(uint8_t)(ch[i-1]/2);}
}
static void reshape(trail_state *s){
 trail_config *c=&s->cfg;build(&c->phrase,c->phrase.seed,c->character,trail_degree_count(trail_masks[c->scale]),top(c));s->changed=1;
}
void trail_init(trail_state *s){
 for(unsigned i=0;i<sizeof *s;i++)((uint8_t *)s)[i]=0;
 s->cfg.length=16;s->cfg.rate=3;s->cfg.density=75;s->cfg.character=35;s->cfg.range=2;s->cfg.gate=65;s->cfg.scale=1;s->cfg.swing=50;
 s->cfg.phrase.seed=0x74726169u;s->rng=0x6c536565u;s->sounding=-1;
 for(int k=0;k<24;k++)s->notes[k]=-1;
 reshape(s);s->changed=0;
}
void trail_new(trail_state *s){trail_checkpoint(s);s->cfg.phrase.seed=random32(&s->rng);reshape(s);}
/* Half a new phrase: a phrase from a fresh seed gives either its notes or its rhythm. */
static void half(trail_state *s,int notes){
 trail_checkpoint(s);trail_phrase t;trail_config *c=&s->cfg;
 build(&t,random32(&s->rng),c->character,trail_degree_count(trail_masks[c->scale]),top(c));
 copy(notes?c->phrase.degree:c->phrase.chance,notes?t.degree:t.chance,32);s->changed=1;
}
void trail_new_notes(trail_state *s){half(s,1);}
void trail_new_rhythm(trail_state *s){half(s,0);}
void trail_remake(trail_state *s){reshape(s);}
/* LOCK (frozen) and ANSWER are play states, not phrase changes: undo keeps them. */
void trail_undo(trail_state *s){if(!s->undo_valid)return;uint8_t frozen=s->cfg.frozen,answer=s->cfg.answer;trail_config t;copy(&t,&s->cfg,sizeof t);copy(&s->cfg,&s->undo,sizeof t);copy(&s->undo,&t,sizeof t);s->cfg.frozen=s->undo.frozen=frozen;s->cfg.answer=s->undo.answer=answer;s->undo_ctl=0;s->changed=1;}
int trail_undo_live(const trail_state *s){
 const trail_config *a=&s->cfg,*b=&s->undo;if(!s->undo_valid)return 0;
 if(a->length!=b->length||a->rate!=b->rate||a->density!=b->density||a->character!=b->character||a->evolution!=b->evolution||a->root!=b->root||
    a->scale!=b->scale||a->range!=b->range||a->gate!=b->gate||a->follow!=b->follow||a->swing!=b->swing||a->phrase.seed!=b->phrase.seed)return 1;
 for(int i=0;i<32;i++)if(a->phrase.degree[i]!=b->phrase.degree[i]||a->phrase.chance[i]!=b->phrase.chance[i])return 1;
 return 0;
}

/* ---- DEVELOP ---- */
void trail_develop(trail_state *s,int move,int start,int len,int dir){
 if(start<0||len<1||len>8||start+len>32)return;
 int max=top(&s->cfg);uint8_t *dg=s->cfg.phrase.degree+start,*ch=s->cfg.phrase.chance+start,d0[8],c0[8];
 copy(d0,dg,len);copy(c0,ch,len);dir=dir<0?-1:1;
 switch(move){
 case TRAIL_SEQUENCE:{int ok=1;for(int i=0;i<len;i++)if(d0[i]+dir<0||d0[i]+dir>max)ok=0;if(!ok)dir=-dir;for(int i=0;i<len;i++)dg[i]=(uint8_t)bound(d0[i]+dir,0,max);break;}
 case TRAIL_INVERT:for(int i=0;i<len;i++)dg[i]=(uint8_t)reflect(2*d0[0]-d0[i],max);break;
 case TRAIL_RETRO:for(int i=0;i<len;i++){dg[i]=d0[len-1-i];ch[i]=c0[len-1-i];}break;
 case TRAIL_DISPLACE:for(int i=0;i<len;i++){int j=(i+len-dir)%len;dg[i]=d0[j];ch[i]=c0[j];}break;
 case TRAIL_AUGMENT:for(int i=0;i<len;i++){dg[i]=d0[i/2];ch[i]=(i&1)?99:c0[i/2];}break; /* twice as slow: the first half fills the cell */
 case TRAIL_DIMINISH:for(int i=0;i<len;i++){int j=(2*i)%len;dg[i]=d0[j];ch[i]=c0[j];}break; /* twice as fast, twice */
 case TRAIL_NUDGE:{int old=d0[0];dg[0]=(uint8_t)bound(old==0?1:old==max?old-1:old+dir,0,max);break;}
 default:return;
 }
 s->changed=1;
}
static const uint8_t mv_calm[TRAIL_MOVES]={35,5,10,5,8,7,30},mv_rest[TRAIL_MOVES]={10,30,15,30,5,5,5};
int trail_pick_move(trail_state *s){
 int c=s->cfg.character,x=rnd(&s->rng,100);
 for(int m=0;m<TRAIL_MOVES;m++){x-=(mv_calm[m]*(100-c)+mv_rest[m]*c)/100;if(x<0)return m;}
 return TRAIL_NUDGE;
}
void trail_evolve(trail_state *s){
 trail_checkpoint(s);int move=trail_pick_move(s),cells=s->cfg.length/4,start=4*rnd(&s->rng,cells),dir=rnd(&s->rng,2)?1:-1;
 if(move==TRAIL_NUDGE)trail_develop(s,move,start+rnd(&s->rng,4),1,dir);else trail_develop(s,move,start,4,dir);
 s->changed=1;
}

/* ---- playback ---- */
static void release(trail_state *s){if(s->sounding>=0)trail_note_off(s->sounding);s->sounding=-1;s->gate_left=0;s->swing_left=0;}
void trail_release(trail_state *s){release(s);}
void trail_stop(trail_state *s){release(s);s->running=s->latched=s->started=0;s->held=0;s->transpose=0;s->elapsed=0;s->phase=0;s->call_n=0;for(int i=0;i<24;i++)s->notes[i]=-1;}
void trail_restart(trail_state *s){release(s);s->started=0;s->step=0;s->elapsed=0;}
void trail_key(trail_state *s,int key,int note,int down,int shift){
 if((unsigned)key>=24)return;
 if(down){s->notes[key]=(int16_t)note;s->held|=1u<<key;s->key=(uint8_t)key;
  s->transpose=(int16_t)(note-60);s->latched=(uint8_t)(shift!=0);
  if(!s->running){s->running=1;trail_restart(s);}
 }else{
  s->held&=~(1u<<key);s->notes[key]=-1;if(shift)s->latched=1;
  if(!s->held&&!s->latched){trail_stop(s);return;}
  if(s->held&&key==s->key)for(int i=23;i>=0;i--)if(s->held&(1u<<i)){s->key=(uint8_t)i;s->transpose=(int16_t)(s->notes[i]-60);break;}
 }
}
int trail_pitch(const trail_state *s,int step,int root,uint16_t mask){
 int degrees[12],n=0;mask&=0xfff;if(!mask)mask=0xfff;
 for(int i=0;i<12;i++)if(mask&(1u<<i))degrees[n++]=i;
 int d=s->cfg.phrase.degree[step&31]%(n*s->cfg.range),pitch=60+root+s->transpose+(d/n)*12+degrees[d%n];
 /* Fold by octaves rather than clipping several notes onto MIDI 127. */
 if(pitch>127)pitch-=((pitch-116)/12)*12;
 if(pitch<0)pitch+=((-pitch+11)/12)*12;
 return pitch;
}
/* SWING (50 straight .. 75): odd steps come late by (swing - 50) * 2 % of a step, as Composer's odd 16ths. */
static int swing_ticks(const trail_state *s,int step){return (step&1)?(s->cfg.swing-50)*2*trail_rates[s->cfg.rate]/100:0;}
static void gate(trail_state *s,int step){
 int rate=trail_rates[s->cfg.rate],g=rate*s->cfg.gate/100,room=rate-swing_ticks(s,step);
 if(g>room)g=room;s->gate_left=(uint16_t)(g>0?g:1);
}
static void fire(trail_state *s,int mode,int root,uint16_t mask){
 s->sounding=(int16_t)trail_note_on(mode,trail_pitch(s,s->step,root,mask),s->key,(!s->step?112:96));gate(s,s->step);
}

/* ---- ANSWER ---- */
static int in_scale(int note,int root,uint16_t mask){return (mask>>(((note-root)%12+12)%12))&1;}
static int snap(int note,int root,uint16_t mask){mask&=0xfff;if(!mask)return note;for(int d=0;d<7;d++){if(in_scale(note-d,root,mask))return note-d;if(in_scale(note+d,root,mask))return note+d;}return note;}
static int scale_step(int note,int dir,int root,uint16_t mask){note=snap(note,root,mask);if(!(mask&0xfff))return note+dir;for(int i=0;i<12;i++){note+=dir;if(in_scale(note,root,mask))break;}return note;}
static int fold(int p){while(p>127)p-=12;while(p<0)p+=12;return p;}
void trail_set_answer(trail_state *s,int on){trail_stop(s);s->cfg.answer=(uint8_t)(on!=0);s->changed=1;}
void trail_call(trail_state *s,int key,int note){
 if(!s->cfg.answer)return;
 if(s->phase==2){release(s);s->phase=0;}                /* the player plays again: the answer stops */
 if(s->phase!=1){s->phase=1;s->call_n=0;s->clock_step=0;s->clock_sub=0;}
 int st=s->clock_step+(s->clock_sub*2>=trail_rates[s->cfg.rate]);if(st>255)st=255;
 int i=s->call_n&&s->call_step[s->call_n-1]>=st?s->call_n-1:s->call_n<TRAIL_CALL?s->call_n++:-1; /* one note a step */
 if(i>=0){s->call_step[i]=(uint8_t)st;s->call_key[i]=(uint8_t)key;s->call_note[i]=(int16_t)note;}
 s->quiet=0;
}
/* The answer to a call: the same rhythm with a new ending (calm), the call transposed by a scale step, or its
 * contour mirrored around its first note (restless). */
static void make_answer(trail_state *s,int root,uint16_t mask){
 int c=s->cfg.character,n=s->call_n,x=rnd(&s->rng,140),kind=x<100-c?0:x<140-c?2:1;
 int dir=rnd(&s->rng,2)?1:-1;s->last_kind=(uint8_t)kind;
 for(int i=0;i<n;i++){
  int p=s->call_note[i];
  if(kind==1)p=snap(2*s->call_note[0]-p,root,mask);else if(kind==2)p=scale_step(p,dir,root,mask);
  s->ans_note[i]=(int16_t)fold(p);
 }
 if(kind==0){
  int last=s->call_note[n-1],near=n>1?s->call_note[n-2]:last,t=((root%12)+12)%12;
  while(t+6<near)t+=12;
  if(t==last)t=scale_step(scale_step(t,1,root,mask),1,root,mask); /* it ended on the root: end higher */
  s->ans_note[n-1]=(int16_t)fold(t);
 }
}
static void answer_tick(trail_state *s,int mode,int root,uint16_t mask){
 int rate=trail_rates[s->cfg.rate];
 if(s->gate_left&&!--s->gate_left)release(s);
 if(s->phase==1){
  if(++s->clock_sub>=rate){s->clock_sub=0;if(s->clock_step<255)s->clock_step++;}
  if(s->call_held)s->quiet=0;else if(++s->quiet>=96&&s->call_n){ /* a beat without keys or new notes */
   make_answer(s,root,mask);s->phase=2;s->ans_i=0;s->clock_step=0;s->clock_sub=0;
  }else return;
 }
 if(s->phase!=2)return;
 if(s->ans_i<s->call_n&&s->call_step[s->ans_i]==s->clock_step&&s->clock_sub==swing_ticks(s,s->clock_step)){
  release(s);int i=s->ans_i++;
  s->sounding=(int16_t)trail_note_on(mode,s->ans_note[i],s->call_key[i],96);gate(s,s->clock_step);
 }
 if(++s->clock_sub>=rate){s->clock_sub=0;if(s->clock_step<255)s->clock_step++;}
 if(s->ans_i>=s->call_n&&s->sounding<0)s->phase=0;     /* done: wait for the next call */
}

void trail_tick(trail_state *s,int mode,int root,uint16_t mask){
 if(s->cfg.answer){answer_tick(s,mode,root,mask);return;}
 if(!s->running)return;
 if(s->gate_left&&!--s->gate_left)release(s);
 if(s->swing_left&&!--s->swing_left)fire(s,mode,root,mask);
 if(s->started&&++s->elapsed<trail_rates[s->cfg.rate])return;
 release(s);s->elapsed=0;
 if(s->started){s->step=(uint8_t)((s->step+1)%s->cfg.length);
  if(!s->step&&!s->cfg.frozen&&s->cfg.evolution&&(((random32(&s->rng)>>16)*100u)>>16)<s->cfg.evolution)trail_evolve(s);
 }else{s->step=0;s->started=1;}
 if(s->cfg.phrase.chance[s->step]>=s->cfg.density)return;
 int late=swing_ticks(s,s->step);
 if(late){s->swing_left=(uint16_t)late;return;}
 fire(s,mode,root,mask);
}
/* Settings and phrase only. Playback always starts stopped after loading. Version 2 (86 words) appends ANSWER
 * and SWING; word 4 is Character (version 1: Motion, loaded as Character). */
int trail_serialize(const trail_state *s,int *v,int cap){
 if(cap<TRAIL_WORDS)return 0;
 const trail_config *c=&s->cfg;
 /* The shared text codec accepts only 0..9999: split RNG words into bytes. */
 int head[20]={2,c->length,c->rate,c->density,c->character,c->evolution,c->root,c->scale,c->range,c->gate,c->follow,c->frozen,(int)(c->phrase.seed>>24),(int)((c->phrase.seed>>16)&255),(int)((c->phrase.seed>>8)&255),(int)(c->phrase.seed&255),(int)(s->rng>>24),(int)((s->rng>>16)&255),(int)((s->rng>>8)&255),(int)(s->rng&255)};
 for(int i=0;i<20;i++)v[i]=head[i];
 /* A concurrent range/scale edit may precede its degree rewrite. Keep the
  * captured row valid even if the saver observes that intermediate phrase. */
 int max=head[8]*trail_degree_count(trail_masks[head[7]])-1;
 for(int i=0;i<32;i++){v[20+i*2]=bound(c->phrase.degree[i],0,max);v[21+i*2]=bound(c->phrase.chance[i],0,99);}
 v[84]=c->answer?1:0;v[85]=bound(c->swing,50,75);return TRAIL_WORDS;
}
int trail_parse(trail_state *s,const int *v,int n){
 if(!((n==TRAIL_WORDS_V1&&v[0]==1)||(n==TRAIL_WORDS&&v[0]==2)))return 0;
 for(int i=1;i<n;i++)if(v[i]<0)return 0;
 if((v[1]!=8&&v[1]!=16&&v[1]!=32)||v[2]>7||v[3]>100||v[4]>100||v[5]>100||v[6]>11||v[7]>=TRAIL_SCALES||v[8]<1||v[8]>3||v[9]<5||v[9]>100||v[10]>1||v[11]>1)return 0;
 for(int i=12;i<20;i++)if(v[i]>255)return 0;
 for(int i=0;i<32;i++)if(v[20+2*i]>=v[8]*trail_degree_count(trail_masks[v[7]])||v[21+2*i]>99)return 0;
 if(n==TRAIL_WORDS&&(v[84]>1||v[85]<50||v[85]>75))return 0;
 trail_stop(s);trail_config *c=&s->cfg;c->length=v[1];c->rate=v[2];c->density=v[3];c->character=v[4];c->evolution=v[5];c->root=v[6];c->scale=v[7];c->range=v[8];c->gate=v[9];c->follow=v[10];c->frozen=v[11];c->phrase.seed=((uint32_t)v[12]<<24)|((uint32_t)v[13]<<16)|((uint32_t)v[14]<<8)|(uint32_t)v[15];s->rng=((uint32_t)v[16]<<24)|((uint32_t)v[17]<<16)|((uint32_t)v[18]<<8)|(uint32_t)v[19];for(int i=0;i<32;i++){c->phrase.degree[i]=v[20+2*i];c->phrase.chance[i]=v[21+2*i];}
 c->answer=n==TRAIL_WORDS?(uint8_t)v[84]:0;c->swing=n==TRAIL_WORDS?(uint8_t)v[85]:50;
 s->undo_valid=s->changed=0;return 1;
}
