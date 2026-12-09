/* sampler+ core part (docs/46): what stays in the firmware for the sampler+ plugin file (plugins/samplerplus, kind
 * "sampler"). SynthSampler vtable slots render / note_on / note_off and the Adsr_render entry (hook.S) go to the
 * plugin if one is loaded, else to the stock functions (a plain sampler, unchanged); synth patches' "op1r" objects
 * reach the plugin through dp_keep_op1r (drumplus/dp_core.c, kept also without the plugin); the synth type browser
 * job is the plugin's (its 'sampler+' row) or the stock one. */
#include "../op1_synth.h"
#include "../kennel/kn_src.h"                    /* page 7's named sources (test build) */

const op1_samplerplus_t *op1_sampler;                             /* set by the plugin loader (plugload.c) */

#define STOCK_RENDER   ((void (*)(void *, int16_t *, const int16_t *))0x01A51A7C)
#define STOCK_NOTE_ON  ((void (*)(void *, const int16_t *))0x01A518F4)
#define STOCK_NOTE_OFF ((void (*)(void *))0x01A51964)
#define STOCK_TYPE_JOB ((void (*)(void *))0x0193FFAC)
int kn_sound_adsr_stock(void *, int16_t *, const int16_t *, const int16_t *);
void sp_fw_render(void *self, int16_t *out, const int16_t *k)
{
    const op1_samplerplus_t *s = op1_sampler;
    uint32_t t0 = op1_cycles();
    if (s) s->render(self, out, k); else STOCK_RENDER(self, out, k);
    const uint32_t c = op1_cycles() - t0;
    sm_cy[SMC_SAMPLER] += c;
#if KN_DIAG
    kd_src(s ? KD_SRC(KD_K_SMP, 0) : KD_SRC_R246, c);
#endif
}
void sp_fw_note_on(void *self, const int16_t *k) { if (op1_sampler) op1_sampler->note_on(self, k); else STOCK_NOTE_ON(self, k); }
void sp_fw_note_off(void *self) { if (op1_sampler) op1_sampler->note_off(self); else STOCK_NOTE_OFF(self); }
int sp_adsr_stock(void *a, int16_t *b, const int16_t *c, const int16_t *d) { return kn_sound_adsr_stock(a,b,c,d); }
void kn_samplerplus_gate(void)
{
    extern volatile uint8_t kn_sampler_adsr_live;
    int s=op1_current_slot();
    kn_sampler_adsr_live=(uint8_t)(op1_sampler && (unsigned)s<8 && ((const volatile int32_t *)0xFF8016E4)[s]==6);
}
void sp_slot_loaded(int slot, void *op1r) { if (op1_sampler) op1_sampler->slot_loaded(slot, op1r); }
/* the boot loads the synth patches before the plugins: once the plugin is in, it gets every slot's "op1r" */
#define SYNTH_PATCHES 0x01DDD7E8
#define JV_CGET ((const void *(*)(const void *, const char *))0x019BEB70)
#define JV_KEY  ((void *(*)(void *, const char *))0x019BFEB4)
void sp_replay(void)
{
    for (int slot = 0; slot < 8; slot++) {
        void *json = (uint8_t *)(SYNTH_PATCHES + slot * 0x38) + 4;
        const void *c = JV_CGET(json, "op1r");                   /* const lookup: no member added */
        sp_slot_loaded(slot, c && ((const uint8_t *)c)[8] == 7 ? JV_KEY(json, "op1r") : 0);
    }
}
void spc_ui_build(void) { if (op1_sampler) op1_sampler->ui_build(); }
void spc_ui_load(void) { if (op1_sampler) op1_sampler->ui_load(); }
void *spc_screen_for(int id) { return op1_sampler ? op1_sampler->screen_for(id) : 0; }
void spc_sync(int editor_open_on_6) { if (op1_sampler) op1_sampler->sync(editor_open_on_6); }
int spc_knob(int knob, int delta) { return op1_sampler ? op1_sampler->knob(knob, delta) : 0; }
int spc_key(int code, int pressed) { return op1_sampler ? op1_sampler->key(code, pressed) : 0; }
int sb_job(void *job, void (*type_job)(void *));                 /* screens/sbrowse.c: an engine's sample browser load */
static void type_job(void *job)
{
    if (sb_job(job, STOCK_TYPE_JOB)) return;
    if (op1_sampler) op1_sampler->type_job(job); else STOCK_TYPE_JOB(job);
}
void sp_type_job(void *job)                                       /* engine loads take the stock job, sampler+ or not */
{                                                                 /* live patch JSON busy meanwhile (kn_drum_synth.c) */
    extern void kn_ds_patch_job_begin(void) __attribute__((weak)), kn_ds_patch_job_end(void) __attribute__((weak));
    if (kn_ds_patch_job_begin) kn_ds_patch_job_begin();
#ifndef OP1_HOST
    if (((int32_t *)job)[2] > 0) {                                /* an engine picked: its defaults, no record (kn_lfo_rec.c) */
        extern void kn_eng_rec_drop(int) __attribute__((weak));
        if (kn_eng_rec_drop) kn_eng_rec_drop(((int32_t *)job)[1] & 7);
    }
#endif
#ifndef OP1_HOST
    extern int kn_pl_job_fill(int, int32_t *, int) __attribute__((weak));   /* light presets: kn_preset_store.c */
    extern void kn_pl_job_done(int, int32_t *) __attribute__((weak));
#define PL_FILL(k, s, n) (kn_pl_job_fill ? kn_pl_job_fill(k, s, n) : 1)
#define PL_DONE(k, s) do { if (kn_pl_job_done) kn_pl_job_done(k, s); } while (0)
#else
#define PL_FILL(k, s, n) 1
#define PL_DONE(k, s) ((void)0)
#endif
    int32_t *psel = (int32_t *)job + 2;
    if (!PL_FILL(0, psel, 1)) { if (kn_ds_patch_job_end) kn_ds_patch_job_end(); return; }
    type_job(job);
    PL_DONE(0, psel);
    if (kn_ds_patch_job_end) kn_ds_patch_job_end();
    extern void kn_presets_loaded(int, int, int) __attribute__((weak));   /* a preset (-index) is the slot's source */
    int32_t sel = ((int32_t *)job)[2];
#ifndef OP1_HOST
    if (sel <= 0 && kn_presets_loaded) kn_presets_loaded(0, ((int32_t *)job)[1] & 7, -sel);
#else
    (void)sel;
#endif
}

int op1_sampler_register(const op1_samplerplus_t *type)
{
    if(op1_sampler || !type || !type->render || !type->note_on || !type->note_off || !type->adsr || !type->slot_loaded || !type->is_plus || !type->type_job || !type->ui_build || !type->ui_load || !type->screen_for || !type->sync || !type->knob || !type->key) return -1;
    void *fdb=((void *(*)(void))0x0196DD38)();                  /* op1_factory.db; written only when the row differs */
    if(op1_db_has(fdb,"SELECT id FROM synth_types WHERE type='sampler+' AND id<>100") &&
       op1_db_write(fdb,"DELETE FROM synth_types WHERE type='sampler+' AND id<>100"))return -1;
    if(!op1_db_has(fdb,"SELECT id FROM synth_types WHERE id=100 AND type='sampler+' AND default_params='[0,0,0,0,0,0,0,0]'") &&
       op1_db_write(fdb,"INSERT OR REPLACE INTO synth_types VALUES(100,'sampler+','[0,0,0,0,0,0,0,0]')"))return -1;
    op1_sampler=type; sp_replay(); kn_samplerplus_gate(); return 0;
}

/* The builder patches R246's checked table loads for the 300-preset option. Read that
 * same load/count, so the browser works with both the stock and relocated table. */
int op1_sampler_preset_count(void)
{
    int n=*(const volatile int32_t *)0x018B6114;
    unsigned cap=*(const volatile uint16_t *)0x01A05FFC;
    return n>=0 && (unsigned)n<=cap && cap<=4096 ? n:0;   /* 1,263 entries at cap 1,024 */
}
const void *op1_sampler_preset(int index)
{
    if(index<0 || index>=op1_sampler_preset_count())return 0;
    uint32_t base=*(const volatile uint16_t *)0x01940032;
    base|=(uint32_t)*(const volatile uint16_t *)0x01940036<<16;
    return (const uint8_t *)base+index*0x38+4;
}
