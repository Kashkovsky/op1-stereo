/* Focused production-model tests; build: cc -fsanitize=address,undefined trail_test.c trail_model.c -o trail_test */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "trail_model.h"
#define OP1_HOST
#include "../../op1_synth.h"
#include "../../seq/seq_text.h"
static int active=-1,ons,offs,lowest=128,highest=-1,last_note=-1,last_key=-1,on_tick=-1,now;
int trail_note_on(int m,int n,int k,int v){(void)m;assert(v>0);assert(active<0);assert(n>=0&&n<128);active=n;ons++;if(n<lowest)lowest=n;if(n>highest)highest=n;last_note=n;last_key=k;on_tick=now;return n;}
void trail_note_off(int n){assert(n==active);active=-1;offs++;}
static void ticks(trail_state *s,int n){while(n--){trail_tick(s,0,s->cfg.root,trail_masks[s->cfg.scale]);now++;}}
static int absi(int x){return x<0?-x:x;}

/* Statistics of one phrase at density 50 over the 28 steps before the cadence tail */
typedef struct { double strong, onsets, leap, pairs, rep, repn; } stats;
static void measure(trail_state *t,stats *st){
 const uint8_t *d=t->cfg.phrase.degree,*c=t->cfg.phrase.chance;int prev=-1;
 for(int i=0;i<32;i++){if(c[i]>=50)continue;st->onsets++;if(!(i&3))st->strong++;if(prev>=0){st->leap+=absi(d[i]-d[prev]);st->pairs++;}prev=i;}
 /* motif repetition: the interval pattern recurs one cell later (cell 4 or 8, whichever repeats more); cadence steps left out */
 double best=0;
 for(int L=4;L<=8;L+=4){int same=0,n=0;for(int i=L+1;i<27;i++){if(i==4||i==5||i==12||i==13)continue;n++;same+=(d[i]-d[i-1])==(d[i-L]-d[i-L-1]);}double f=(double)same/n;if(f>best)best=f;}
 st->rep+=best;st->repn++;
}
static void character_stats(int character,stats *st){
 memset(st,0,sizeof *st);trail_state t;
 for(int seed=1;seed<=400;seed++){trail_init(&t);t.cfg.character=(uint8_t)character;t.cfg.phrase.seed=0x9e3779b9u*(uint32_t)seed;trail_remake(&t);measure(&t,st);}
}
static void set_cell(trail_state *s,int start,const uint8_t *d,const uint8_t *c){memcpy(s->cfg.phrase.degree+start,d,4);memcpy(s->cfg.phrase.chance+start,c,4);}
static void expect_cell(const trail_state *s,int start,const uint8_t *d,const uint8_t *c){assert(!memcmp(s->cfg.phrase.degree+start,d,4));if(c)assert(!memcmp(s->cfg.phrase.chance+start,c,4));}

int main(void){trail_state s,t;trail_init(&s);trail_init(&t);assert(!memcmp(&s.cfg,&t.cfg,sizeof s.cfg));
 int v[TRAIL_WORDS];assert(trail_serialize(&s,v,TRAIL_WORDS)==TRAIL_WORDS);assert(v[0]==2);assert(trail_parse(&t,v,TRAIL_WORDS));assert(!memcmp(&s.cfg,&t.cfg,sizeof s.cfg));
 char row[520];int decoded[TRAIL_WORDS];int len=sq_join(row,sizeof row,v,TRAIL_WORDS);assert(sq_split(row,len,decoded,TRAIL_WORDS)==TRAIL_WORDS);assert(trail_parse(&t,decoded,TRAIL_WORDS));assert(!memcmp(&s.cfg,&t.cfg,sizeof s.cfg)&&s.rng==t.rng);
 for(int i=0;i<TRAIL_WORDS;i++){int old=v[i];v[i]=-1;assert(!trail_parse(&t,v,TRAIL_WORDS));v[i]=old;}
 /* v2: answer and swing round-trip, out-of-range values refused, the wrong length for the version refused */
 s.cfg.answer=1;s.cfg.swing=66;s.cfg.frozen=1;trail_serialize(&s,v,TRAIL_WORDS);len=sq_join(row,sizeof row,v,TRAIL_WORDS);assert(sq_split(row,len,decoded,TRAIL_WORDS)==TRAIL_WORDS);
 assert(trail_parse(&t,decoded,TRAIL_WORDS)&&t.cfg.answer==1&&t.cfg.swing==66&&t.cfg.frozen==1);
 v[85]=49;assert(!trail_parse(&t,v,TRAIL_WORDS));v[85]=76;assert(!trail_parse(&t,v,TRAIL_WORDS));v[85]=66;v[84]=2;assert(!trail_parse(&t,v,TRAIL_WORDS));v[84]=1;
 assert(!trail_parse(&t,v,TRAIL_WORDS_V1));
 /* v1: a version 1 row (84 words, word 4 = Motion) loads with answer off, straight swing, Character = the old Motion, frozen = LOCK */
 {int v1[TRAIL_WORDS];memcpy(v1,v,sizeof v1);v1[0]=1;v1[4]=80;v1[11]=1;
  len=sq_join(row,sizeof row,v1,TRAIL_WORDS_V1);assert(sq_split(row,len,decoded,TRAIL_WORDS)==TRAIL_WORDS_V1);
  t.cfg.answer=1;t.cfg.swing=70;assert(trail_parse(&t,decoded,TRAIL_WORDS_V1));
  assert(t.cfg.answer==0&&t.cfg.swing==50&&t.cfg.character==80&&t.cfg.frozen==1);
  for(int i=0;i<32;i++)assert(t.cfg.phrase.degree[i]==v1[20+2*i]&&t.cfg.phrase.chance[i]==v1[21+2*i]);
  assert(!trail_parse(&t,v1,TRAIL_WORDS));}
 trail_init(&s);

 trail_phrase phrase=s.cfg.phrase;trail_key(&s,7,60,1,0);ticks(&s,16000);assert(!memcmp(&phrase,&s.cfg.phrase,sizeof phrase));trail_key(&s,7,60,0,0);assert(!s.running&&active<0);
 /* evolution: one development move per loop end; undo restores it exactly */
 s.cfg.evolution=100;trail_key(&s,7,60,1,1);ticks(&s,16*24);phrase=s.cfg.phrase;
 {int moved=0;for(int k=0;k<8&&!moved;k++){trail_config before=s.cfg;ticks(&s,16*24);moved=memcmp(&before.phrase,&s.cfg.phrase,sizeof phrase)!=0;
   if(moved){trail_config after=s.cfg;trail_undo(&s);assert(!memcmp(&before,&s.cfg,sizeof before));trail_undo(&s);assert(!memcmp(&after,&s.cfg,sizeof after));}}
  assert(moved);}
 /* LOCK (frozen) survives undo and stops evolution */
 s.cfg.frozen=1;trail_undo(&s);assert(s.cfg.frozen);trail_undo(&s);assert(s.cfg.frozen);phrase=s.cfg.phrase;ticks(&s,32000);assert(!memcmp(&phrase,&s.cfg.phrase,sizeof phrase));trail_stop(&s);assert(active<0);assert(ons==offs);
 trail_config before=s.cfg;trail_new(&s);assert(memcmp(&before.phrase,&s.cfg.phrase,sizeof phrase));trail_undo(&s);assert(!memcmp(&before,&s.cfg,sizeof before));
 /* new notes on the same rhythm / a new rhythm for the same notes, each undoable */
 before=s.cfg;trail_new_notes(&s);assert(!memcmp(before.phrase.chance,s.cfg.phrase.chance,32)&&memcmp(before.phrase.degree,s.cfg.phrase.degree,32));trail_undo(&s);assert(!memcmp(&before,&s.cfg,sizeof before));
 before=s.cfg;trail_new_rhythm(&s);assert(!memcmp(before.phrase.degree,s.cfg.phrase.degree,32)&&memcmp(before.phrase.chance,s.cfg.phrase.chance,32));trail_undo(&s);assert(!memcmp(&before,&s.cfg,sizeof before));
 /* develop now: one move, undo restores */
 before=s.cfg;for(int k=0;k<20&&!memcmp(&before.phrase,&s.cfg.phrase,sizeof phrase);k++)trail_evolve(&s);
 assert(memcmp(&before.phrase,&s.cfg.phrase,sizeof phrase));trail_undo(&s);assert(!memcmp(&before,&s.cfg,sizeof before));
 trail_key(&s,7,60,1,0);trail_key(&s,9,62,1,0);trail_key(&s,9,62,0,0);assert(s.transpose==0);trail_key(&s,7,60,0,0);assert(!s.running);
 trail_key(&s,7,60,1,0);trail_key(&s,7,60,0,1);assert(s.running&&s.latched);trail_restart(&s);ticks(&s,1);assert(s.step==0);trail_stop(&s);
 for(int sc=0;sc<8;sc++)for(int root=0;root<12;root++)for(int tr=-100;tr<=100;tr+=10){s.transpose=tr;for(int i=0;i<32;i++){int p=trail_pitch(&s,i,root,trail_masks[sc]);assert(p>=0&&p<128);assert(trail_masks[sc]&(1<<((p-root-tr+1200)%12)));}}
 for(int sc=0;sc<8;sc++)for(int ch=0;ch<=100;ch+=50)for(int rg=1;rg<=3;rg++){trail_init(&t);t.cfg.scale=sc;t.cfg.character=ch;t.cfg.range=rg;trail_remake(&t);trail_serialize(&t,v,TRAIL_WORDS);assert(trail_parse(&s,v,TRAIL_WORDS));for(int i=0;i<32;i++)assert(s.cfg.phrase.degree[i]<rg*trail_degree_count(trail_masks[sc])&&s.cfg.phrase.chance[i]<100);}
 trail_init(&t);t.cfg.scale=6;t.cfg.range=1;t.cfg.phrase.degree[3]=35;assert(trail_serialize(&t,v,TRAIL_WORDS)==TRAIL_WORDS);assert(trail_parse(&s,v,TRAIL_WORDS)&&s.cfg.phrase.degree[3]==4);
 /* deterministic per seed */
 trail_init(&s);trail_init(&t);s.cfg.character=t.cfg.character=90;s.cfg.phrase.seed=t.cfg.phrase.seed=12345;trail_remake(&s);trail_remake(&t);assert(!memcmp(&s.cfg.phrase,&t.cfg.phrase,sizeof phrase));

 /* CHARACTER statistics over 400 seeds at each end */
 stats calm,rest;character_stats(0,&calm);character_stats(100,&rest);
 double calm_strong=calm.strong/calm.onsets,rest_strong=rest.strong/rest.onsets,calm_leap=calm.leap/calm.pairs,rest_leap=rest.leap/rest.pairs,calm_rep=calm.rep/calm.repn,rest_rep=rest.rep/rest.repn;
 printf("character 0 / 100: strong-beat onset share %.2f / %.2f, mean |interval| %.2f / %.2f degrees, motif repetition %.2f / %.2f\n",calm_strong,rest_strong,calm_leap,rest_leap,calm_rep,rest_rep);
 assert(calm_strong>rest_strong+0.15);assert(calm_strong>0.45);
 assert(rest_leap>calm_leap*1.5);
 assert(calm_rep>0.6&&calm_rep>rest_rep+0.2);
 /* phrase ends: step 28 (last beat of 32 steps) is a root at calm */
 {trail_state u;int roots=0;for(int seed=1;seed<=100;seed++){trail_init(&u);u.cfg.character=0;u.cfg.phrase.seed=(uint32_t)seed*7919u;trail_remake(&u);roots+=u.cfg.phrase.degree[28]%7==0&&u.cfg.phrase.chance[28]==0;}assert(roots==100);}

 /* DEVELOP moves on one cell (minor, range 2: degrees 0..13) */
 {trail_init(&s);const uint8_t d[4]={3,5,4,7},c[4]={0,40,90,20};
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_SEQUENCE,4,4,1);expect_cell(&s,4,(const uint8_t[]){4,6,5,8},c);
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_SEQUENCE,4,4,-1);expect_cell(&s,4,(const uint8_t[]){2,4,3,6},c);
  set_cell(&s,4,(const uint8_t[]){10,12,13,11},c);trail_develop(&s,TRAIL_SEQUENCE,4,4,1);expect_cell(&s,4,(const uint8_t[]){9,11,12,10},c); /* at the top: down */
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_INVERT,4,4,1);expect_cell(&s,4,(const uint8_t[]){3,1,2,1},c);   /* around 3: 3,1,2,-1 -> reflected 1 */
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_RETRO,4,4,1);expect_cell(&s,4,(const uint8_t[]){7,4,5,3},(const uint8_t[]){20,90,40,0});
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_DISPLACE,4,4,1);expect_cell(&s,4,(const uint8_t[]){7,3,5,4},(const uint8_t[]){20,0,40,90});
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_DISPLACE,4,4,-1);expect_cell(&s,4,(const uint8_t[]){5,4,7,3},(const uint8_t[]){40,90,20,0});
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_AUGMENT,4,4,1);expect_cell(&s,4,(const uint8_t[]){3,3,5,5},(const uint8_t[]){0,99,40,99});
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_DIMINISH,4,4,1);expect_cell(&s,4,(const uint8_t[]){3,4,3,4},(const uint8_t[]){0,90,0,90});
  set_cell(&s,4,d,c);trail_develop(&s,TRAIL_NUDGE,5,1,-1);expect_cell(&s,4,(const uint8_t[]){3,4,4,7},c);
  /* the other cells are untouched */
  trail_init(&t);for(int i=0;i<32;i++)if(i<4||i>7)assert(s.cfg.phrase.degree[i]==t.cfg.phrase.degree[i]);
  /* Character weights the moves: calm mostly sequence / nudge, restless mostly inversion / displacement */
  int cnt[2][TRAIL_MOVES];memset(cnt,0,sizeof cnt);
  for(int e=0;e<2;e++){trail_init(&s);s.cfg.character=(uint8_t)(e*100);for(int k=0;k<2000;k++)cnt[e][trail_pick_move(&s)]++;}
  assert(cnt[0][TRAIL_SEQUENCE]+cnt[0][TRAIL_NUDGE]>1100&&cnt[1][TRAIL_INVERT]+cnt[1][TRAIL_DISPLACE]>1000);
  assert(cnt[0][TRAIL_INVERT]+cnt[0][TRAIL_DISPLACE]<cnt[1][TRAIL_INVERT]+cnt[1][TRAIL_DISPLACE]);}

 /* SWING: odd steps come late by (swing - 50) * 2 % of a step */
 {trail_init(&s);s.cfg.density=100;s.cfg.swing=75;s.cfg.rate=3;now=0;trail_key(&s,7,60,1,0);int seen[4]={-1,-1,-1,-1};
  for(int k=0;k<4*24;k++){int before_ons=ons;ticks(&s,1);if(ons!=before_ons)seen[s.step]=on_tick;}
  assert(seen[0]==0&&seen[1]==24+12&&seen[2]==48&&seen[3]==72+12);trail_stop(&s);}

 /* ANSWER: the call is recorded (no notes from Trail meanwhile), then one beat of silence brings the answer */
 for(int ch=0;ch<=100;ch+=50){
  trail_init(&s);s.cfg.character=(uint8_t)ch;trail_set_answer(&s,1);assert(s.cfg.answer&&!s.running);
  int base=ons;now=0;
  /* the call: D4 Eb4 F4 G4 (C minor) on steps 0, 1, 2, 4 at 1/16 (24 ticks), keys held while played */
  const int call[4]={62,63,65,67},at[4]={0,1,2,4};int k=0;
  for(int tk=0;tk<5*24;tk++){if(k<4&&tk==at[k]*24){s.call_held=1u<<k;trail_call(&s,k,call[k]);k++;}if(tk==at[3]*24+10)s.call_held=0;ticks(&s,1);}
  assert(ons==base&&s.phase==1&&s.call_n==4);
  /* a held key keeps it listening */
  s.call_held=1;ticks(&s,200);assert(ons==base&&s.phase==1);s.call_held=0;
  ticks(&s,95);assert(ons==base);
  int start=now;ticks(&s,1);assert(ons==base+1&&s.phase==2);
  int got[4]={last_note},when[4]={on_tick-start};
  for(int i=1;i<4;i++){int b=ons;while(ons==b)ticks(&s,1);got[i]=last_note;when[i]=on_tick-start;}
  for(int i=0;i<4;i++){assert(when[i]==at[i]*24);assert(trail_masks[1]&(1<<((got[i]+1200)%12)));}
  int kind=s.last_kind;
  if(kind==0){for(int i=0;i<3;i++)assert(got[i]==call[i]);assert(got[3]!=call[3]);}
  if(kind==1){assert(got[0]==call[0]);for(int i=1;i<4;i++)assert((got[i]-got[0])*(call[i]-call[0])<0);}  /* the contour mirrored */
  if(kind==2){int dir=got[0]>call[0]?1:-1;for(int i=0;i<4;i++){assert((got[i]-call[i])*dir>0&&absi(got[i]-call[i])<=2);}}
  printf("answer at character %d: kind %d (0 vary, 1 mirror, 2 transpose): %d %d %d %d\n",ch,kind,got[0],got[1],got[2],got[3]);
  ticks(&s,200);assert(s.phase==0&&active<0);
  /* a new call during an answer silences it at once */
  trail_call(&s,0,60);s.call_held=0;ticks(&s,96);assert(s.phase==2&&active>=0);trail_call(&s,1,62);assert(active<0&&s.phase==1&&s.call_n==1);
  int b=ons;ticks(&s,50);assert(ons==b);
  trail_set_answer(&s,0);assert(!s.cfg.answer&&s.phase==0&&active<0);
 }
 /* answer kinds by Character: calm mostly varies the ending, restless mostly mirrors */
 {int kinds[2][3];memset(kinds,0,sizeof kinds);
  for(int e=0;e<2;e++)for(int r=0;r<300;r++){trail_init(&s);s.rng=(uint32_t)r*2654435761u;s.cfg.character=(uint8_t)(e*100);trail_set_answer(&s,1);trail_call(&s,0,60);trail_call(&s,1,64);ticks(&s,96);kinds[e][s.last_kind]++;trail_stop(&s);}
  assert(kinds[0][0]>kinds[0][1]+150&&kinds[1][1]>kinds[1][0]+150);}
 /* OFF: the phrase plays from a held key as before */
 trail_init(&s);trail_set_answer(&s,0);{int b=ons;trail_key(&s,7,60,1,0);ticks(&s,24*16);assert(ons>b+4);trail_stop(&s);}
 assert(ons==offs);printf("TRAIL model passed: %d note on/off pairs; deterministic phrase, repeat/lock, develop moves, undo, held/latch, restart, save v1/v2, scale bounds, swing, answer\n",ons);return 0;}
