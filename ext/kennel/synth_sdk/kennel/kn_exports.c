/*
 * Core symbols a plugin file may import (docs/plugin-format.md "Imports"), by ELF name (with the C underscore).
 * Add a symbol here when a plugin needs it; never remove or change one a released plugin uses.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#include "../op1_synth.h"
#include "../seq/seq_text.h"
#include "../op1_feature.h"
#include "../op1_feature_tape.h"
#include "../op1_feature_seq.h"
#include "../op1_feature_midi.h"
#include "../op1_feature_sampler.h"
#include "kn_load.h"
#include "kn_gfx.h"
#include "../op1_feature_drum_synth.h"
#include "../op1_feature_sound.h"
#include "../op1_input.h"
#include "../op1_bus.h"
#if KN_DIAG
#include "kn_diag.h"
#endif
#include "kn_l1.h"
#include "../op1_feature_lforec.h"
#include "../op1_keyvel.h"
#include "../op1_keyfilter.h"
#include "../f3/him_f3.h"                              /* facet3d: f3/him_f3*.c, built into the core */

extern volatile int32_t tm_xoff;                              /* tape/tm.c */
int kn_switch_count(void), kn_switch_get(int i);
const char *kn_switch_label(int i);
void kn_switch_set(int i, int on);
#include "kn_setpage.h"
int32_t sf_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c);   /* kn_text.c */
void kn_demo_draw(void *r, int shift), kn_demo_turn(int knob, int st), kn_demo_push(int knob);   /* screens/soon.c */

void *read_fx_param_safe(int slot, int pos);
/* clock pages (screens/sysmon.c, usbout.c, settings.c as files): their core sides */
extern volatile uint32_t sm_aud_busy, sm_aud_max, sm_aud_max_period, sm_wb[SMC_N + 2], sm_wb_reset, sm_gap_min, sm_wb_fxn;
extern void *volatile sm_idle_obj;
extern volatile uint32_t *const sm_ps_prof, *const sm_dp_prof;
extern volatile int32_t *const sm_db_err;
extern volatile uint8_t usb_tracks_live;
extern uint8_t ci_beats, ci_click, ci_click_fx;
void usbout_save(int on), countin_save(int idx), click_save(int v), clickfx_save(int v);
extern uint8_t kn_pick_idx; void pick_save(int v);   /* PICKER STEP (screens/settings_store.c) */

extern volatile uint32_t kn_loaded,kn_failed,kn_skipped,kn_shed_voices,kn_arena_lo,kn_arena_hi;
extern volatile uint32_t kn_bt_split[8], kn_bt_kennel[2], kn_lz_on;
extern volatile uint32_t kn_hang[];                     /* kennel/kn_wdog.c */
int sp_adsr_stock(void *,int16_t *,const int16_t *,const int16_t *);
void dpu_sync_auto(void);
void op1_clock_tm(int32_t out[6]);                              /* kennel/kn_core.c */
const kn_export kn_exports[] = {
    {"_op1_harmony_context",(uint32_t)op1_harmony_context},
    {"_op1_seq_note_on_quantized",(uint32_t)op1_seq_note_on_quantized},
    {"_op1_input_tuner_active",(uint32_t)op1_input_tuner_active},
    {"_op1_input_gain_db",(uint32_t)op1_input_gain_db},
    {"_op1_screen_draw_cached",(uint32_t)op1_screen_draw_cached},
    {"_op1_screen_cached_extra",(uint32_t)op1_screen_cached_extra},   /* static drawing joins the cached prefix */
    {"_op1_screen_hash",(uint32_t)op1_screen_hash},             /* frame skip (screens/guiskip.c, op1r 59) */
    {"_op1_screen_redraw",(uint32_t)op1_screen_redraw},
    {"_op1_screen_regions",(uint32_t)op1_screen_regions},       /* static / dynamic screen regions (op1r 59) */
    {"_op1_screen_static",(uint32_t)op1_screen_static},
    {"_op1_screen_static_done",(uint32_t)op1_screen_static_done},
    {"_op1_screen_static_dirty",(uint32_t)op1_screen_static_dirty},
    {"_op1_gfx_heavy",(uint32_t)op1_gfx_heavy},             /* the frame governor's level, kennel/kn_gfx.c */
    {"_op1_drum_synth_register",(uint32_t)op1_drum_synth_register},
    {"_op1_drum_synth_svg",(uint32_t)op1_drum_synth_svg},
    {"_op1_drum_synth_save_epoch",(uint32_t)op1_drum_synth_save_epoch},
    {"_op1_drum_synth_patch_busy",(uint32_t)op1_drum_synth_patch_busy},
    {"_op1_drum_synth_stock_type",(uint32_t)op1_drum_synth_stock_type},
    {"_op1_drum_synth_stock_normalize",(uint32_t)op1_drum_synth_stock_normalize},
    {"_op1_sampler_preset_count",(uint32_t)op1_sampler_preset_count},
    {"_op1_sampler_preset",(uint32_t)op1_sampler_preset},
    {"_op1_sampler_register",(uint32_t)op1_sampler_register},
    {"_sp_adsr_stock",(uint32_t)sp_adsr_stock},
    {"_sb_open",(uint32_t)sb_open}, {"_sb_close",(uint32_t)sb_close}, {"_sb_is_open",(uint32_t)sb_is_open},   /* sample browser */
    {"_sb_turn",(uint32_t)sb_turn}, {"_sb_pick",(uint32_t)sb_pick}, {"_sb_page",(uint32_t)sb_page},          /* (screens/sbrowse.c) */
    {"_dpu_sync_auto",(uint32_t)dpu_sync_auto},
    {"_sm_cy",(uint32_t)sm_cy},
#if KN_DIAG                                                    /* monitor page 7: the test build only (rows kept in place) */
    {"_kd_view",(uint32_t)kd_view}, {"_kd_reset",(uint32_t)kd_reset}, {"_kd_set_mode",(uint32_t)kd_set_mode},   /* diagnostic */
#endif
    {"_op1_l1_claim",(uint32_t)op1_l1_claim}, {"_op1_l1_claim_state",(uint32_t)op1_l1_claim_state}, {"_op1_l1_sine_quarter",(uint32_t)op1_l1_sine_quarter},   /* L1 pool (kn_l1.c) */
#if KN_DIAG
    {"_kd_set_l1",(uint32_t)kd_set_l1},
    {"_kd_set_switch",(uint32_t)kd_set_switch},                                                                /* page 7 switches */
#endif
    {"_kn_arena_lo",(uint32_t)&kn_arena_lo}, {"_kn_arena_hi",(uint32_t)&kn_arena_hi},                         /* the code arena (scale.c) */
#if KN_DIAG
    {"_kd_h0_view",(uint32_t)kd_h0_view},                                                                      /* monitor page 4: heap 0 */
    {"_kd_live",(uint32_t)kd_live},                                                                            /* page 7 shows: counters on */
    {"_kd_engine_name",(uint32_t)kd_engine_name},                                                              /* counters: page 7 */
#endif
    {"_kn_loaded",(uint32_t)&kn_loaded}, {"_kn_failed",(uint32_t)&kn_failed}, {"_kn_skipped",(uint32_t)&kn_skipped},
    {"_kn_shed_voices",(uint32_t)&kn_shed_voices},
    {"_kn_bt_split",(uint32_t)&kn_bt_split}, {"_kn_bt_kennel",(uint32_t)&kn_bt_kennel},   /* boot stage ms (kn_boottime.c) */
    {"_kn_hang",(uint32_t)&kn_hang},                     /* the last hang's record (kn_wdog.c), monitor page 4 */
    {"_kn_lz_on",(uint32_t)&kn_lz_on},                   /* lazy stock screens this boot (kn_lzscr.c) */   /* soft overload: voices shed (kennel/kn_shed.c) */
    { "_op1_sound_fade", (uint32_t)op1_sound_fade },
    { "_op1_sound_apply", (uint32_t)op1_sound_apply },
    { "_op1_sound_editor_open", (uint32_t)op1_sound_editor_open },
    { "_op1_sound_engine", (uint32_t)op1_sound_engine },
    { "_op1_sound_fx", (uint32_t)op1_sound_fx },
    { "_op1_sound_fx_ready", (uint32_t)op1_sound_fx_ready },
    { "_op1_sound_lfo_ready", (uint32_t)op1_sound_lfo_ready },
    { "_op1_eng_page",        (uint32_t)op1_eng_page },
    { "_op1_dbg",             (uint32_t)op1_dbg },
    { "_op1_fx_page",         (uint32_t)op1_fx_page },
    { "_op1_fx_wrap",         (uint32_t)op1_fx_wrap },
    { "_op1_engine_knob_steps", (uint32_t)op1_engine_knob_steps },
    { "_op1_engine_shift", (uint32_t)op1_engine_shift },
    { "_op1_fx_shift",     (uint32_t)op1_fx_shift },          /* kennel/kn_fxshift.h (dispatcher.c) */
    { "_op1_lfo_record",       (uint32_t)op1_lfo_record },        /* op1_feature_lforec.h (kennel/kn_lfo_rec.c) */
    { "_op1_lfo_record_store", (uint32_t)op1_lfo_record_store },
    { "_op1_shift_steps",      (uint32_t)op1_shift_steps },       /* (dispatcher.c) */
    { "_op1_engine_record",       (uint32_t)op1_engine_record },        /* op1_plugin.h, an engine's record (kennel/kn_lfo_rec.c) */
    { "_op1_engine_record_store", (uint32_t)op1_engine_record_store },
    { "_op1_engine_shift_record", (uint32_t)op1_engine_shift_record },  /* (dispatcher.c) */
    { "_op1_engine_data",       (uint32_t)op1_engine_data },          /* op1_plugin.h, an engine's data (kennel/kn_lfo_rec.c) */
    { "_op1_engine_data_store", (uint32_t)op1_engine_data_store },
    { "_op1_engine_word_set",   (uint32_t)op1_engine_word_set },      /* op1_plugin.h, an engine's words 5..7 from its input (kennel/kn_eng_hooks.c) */
    { "_op1_fx_push_bit",  (uint32_t)op1_fx_push_bit },
    { "_op1_sc_source",       (uint32_t)op1_sc_source },  /* sidechain sources (screens/fxroute.c, op1r 52) */
    { "_read_fx_param_safe",  (uint32_t)read_fx_param_safe },
    { "_sq_text",             (uint32_t)sq_text },
    { "_sq_line",             (uint32_t)sq_line },
    { "_sq_num",              (uint32_t)sq_num },
    { "_sq_cat",              (uint32_t)sq_cat },
    { "_sq_node_rotate",      (uint32_t)sq_node_rotate },
    { "_sq_synth_knobs_live", (uint32_t)sq_synth_knobs_live },
    { "_sq_fx_knobs_live",    (uint32_t)sq_fx_knobs_live },
    { "_op1_note_on",         (uint32_t)op1_note_on },        /* feature API (op1_feature.h) */
    { "_op1_note_off",        (uint32_t)op1_note_off },
    { "_op1_music",           (uint32_t)&op1_music },
    { "_op1_music_publish",   (uint32_t)op1_music_publish },  /* feature services */
    { "_op1_alloc",           (uint32_t)op1_alloc },
    { "_op1_toast",           (uint32_t)op1_toast },
    { "_op1_midi_send",       (uint32_t)op1_midi_send },
    { "_op1_setting_get",     (uint32_t)op1_setting_get },
    { "_op1_setting_set",     (uint32_t)op1_setting_set },
    { "_op1_setting_value",   (uint32_t)op1_setting_value },
    { "_op1_setting_get_str", (uint32_t)op1_setting_get_str },
    { "_op1_key_velocity",    (uint32_t)&op1_key_velocity },  /* op1_keyvel.h: key velocity (kennel/kn_keys.c) */
    { "_op1_key_filter",      (uint32_t)&op1_key_filter },    /* op1_keyfilter.h: the trigger guard (kennel/kn_midi.c) */
    { "_op1_key_push",        (uint32_t)op1_key_push },
    { "_op1_setting_set_str", (uint32_t)op1_setting_set_str },
    { "_sm_aud_busy",         (uint32_t)&sm_aud_busy },       /* clock pages: sysmon (screens/sysmon_core.c) */
    { "_sm_aud_max",          (uint32_t)&sm_aud_max },
    { "_sm_aud_max_period",   (uint32_t)&sm_aud_max_period },
    { "_sm_wb",               (uint32_t)&sm_wb },             /* the slowest block's split since the page asked */
    { "_sm_wb_reset",         (uint32_t)&sm_wb_reset },
    { "_sm_gap_min",          (uint32_t)&sm_gap_min },
    { "_sm_wb_fxn",           (uint32_t)&sm_wb_fxn },         /* synth / drum FX renders in the slowest block */
    { "_sm_idle_obj",         (uint32_t)&sm_idle_obj },
    { "_sm_ps_prof",          (uint32_t)&sm_ps_prof },
    { "_sm_dp_prof",          (uint32_t)&sm_dp_prof },
    { "_sm_db_err",           (uint32_t)&sm_db_err },
    { "_usb_tracks_live",     (uint32_t)&usb_tracks_live },   /* usbout (screens/usbtrack.c, settings_store.c) */
    { "_usbout_save",         (uint32_t)usbout_save },
    { "_op1_countin_register", (uint32_t)op1_countin_register },
    { "_op1_countin_start", (uint32_t)op1_countin_start },
    { "_op1_countin_pending", (uint32_t)op1_countin_pending },
    { "_op1_countin_cancel", (uint32_t)op1_countin_cancel },
    { "_ci_beats",            (uint32_t)&ci_beats },          /* settings (tape/countin.c, settings_store.c) */
    { "_ci_click",            (uint32_t)&ci_click },          /* metronome sound (tape/countin.c, settings red) */
    { "_countin_save",        (uint32_t)countin_save },
    { "_click_save",          (uint32_t)click_save },
    { "_ci_click_fx",         (uint32_t)&ci_click_fx },       /* the click through the master FX (kennel/kn_tape.c, settings red push) */
    { "_clickfx_save",        (uint32_t)clickfx_save },
    { "_tm_pos",              (uint32_t)tm_pos },             /* tape features (op1_feature_tape.h) */
    { "_tm_n",                (uint32_t)&tm_n },
    { "_tm_xoff",             (uint32_t)&tm_xoff },           /* STEFAN's transport keep-alive jumps (tape/tm.c; midiseq) */
    { "_pu_mode",             (uint32_t)&pu_mode },
    { "_op1_db_last_err",     (uint32_t)&op1_db_last_err },   /* op1_db_write (op1_synth.h): tape markers */
    { "_op1_key_down",        (uint32_t)op1_key_down },
    { "_op1_key_up",          (uint32_t)op1_key_up },
    { "_op1_text_entry",       (uint32_t)op1_text_entry },      /* text entry, undo area, tape edits (Maiko rebuild) */
    { "_op1_text_entry_close", (uint32_t)op1_text_entry_close },
    { "_op1_text_entry_open",  (uint32_t)op1_text_entry_open },
    { "_op1_undo_area",        (uint32_t)op1_undo_area },
    { "_op1_fx_big",           (uint32_t)op1_fx_big },
    { "_op1_fx_fast",          (uint32_t)op1_fx_fast },
    { "_op1_tape_edit_now",    (uint32_t)op1_tape_edit_now },
    { "_op1_snapshot_defer",   (uint32_t)op1_snapshot_defer },   /* snapshot save hook (kn_save.c) */
    { "_op1_snapshot_save",    (uint32_t)op1_snapshot_save },
    { "_op1_snapshot_name_exists", (uint32_t)op1_snapshot_name_exists },
    { "_op1_preset_source",    (uint32_t)op1_preset_source },    /* preset tools (kn_preset_tools.c) */
    { "_op1_preset_pick",      (uint32_t)op1_preset_pick },
    { "_op1_preset_overwrite", (uint32_t)op1_preset_overwrite },
    { "_op1_preset_rename",    (uint32_t)op1_preset_rename },
    { "_op1_preset_delete",    (uint32_t)op1_preset_delete },
    { "_op1_save_clock",       (uint32_t)op1_save_clock },
    { "_op1_save_clock_show",  (uint32_t)op1_save_clock_show },
    { "_op1_mode_key_held",    (uint32_t)op1_mode_key_held },
    { "_op1_seq_note_on",     (uint32_t)op1_seq_note_on },    /* sequencer types (op1_feature_seq.h) */
    { "_op1_seq_note_off",    (uint32_t)op1_seq_note_off },
    { "_op1_seq_press_play",  (uint32_t)op1_seq_press_play },
    { "_op1_seq_playing",     (uint32_t)op1_seq_playing },
    { "_op1_seq_position",    (uint32_t)op1_seq_position },
    { "_sq_dot",              (uint32_t)sq_dot },
    { "_sq_join",             (uint32_t)sq_join },
    { "_sq_split",            (uint32_t)sq_split },
    { "_sq_store_load",       (uint32_t)sq_store_load },
    { "_sq_store_dirty",      (uint32_t)sq_store_dirty },
    { "_op1_storage",          (uint32_t)op1_storage },          /* storage walk (kn_storage.c) */
    { "_op1_storage_refresh",  (uint32_t)op1_storage_refresh },
    { "_op1_flash_open",          (uint32_t)op1_flash_open },   /* flash check (kn_flash.c) */
    { "_op1_flash_close",         (uint32_t)op1_flash_close },
    { "_op1_flash_shown",         (uint32_t)op1_flash_shown },
    { "_op1_flash_draw",          (uint32_t)op1_flash_draw },
    { "_op1_flash_push",          (uint32_t)op1_flash_push },
    { "_op1_flash_counts",        (uint32_t)op1_flash_counts },
    { "_op1_tape_write_now",   (uint32_t)op1_tape_write_now },   /* tape writeback, flush (kn_tape.c) */
    { "_op1_tape_read_old",    (uint32_t)op1_tape_read_old },
    { "_op1_tape_flush",       (uint32_t)op1_tape_flush },
    { "_op1_tape_read",        (uint32_t)op1_tape_read },        /* undo: range read and restore */
    { "_op1_tape_restore",     (uint32_t)op1_tape_restore },
    { "_op1_tape_clips_get",   (uint32_t)op1_tape_clips_get },   /* undo: clip rows (kn_clips.c) */
    { "_op1_tape_clips_set",   (uint32_t)op1_tape_clips_set },
    { "_op1_file_open",          (uint32_t)op1_file_open },   /* files under /yaffs2/user/ (kn_files.c) */
    { "_op1_file_read",          (uint32_t)op1_file_read },
    { "_op1_file_write",         (uint32_t)op1_file_write },
    { "_op1_file_seek",          (uint32_t)op1_file_seek },
    { "_op1_file_close",         (uint32_t)op1_file_close },
    { "_op1_file_unlink",        (uint32_t)op1_file_unlink },
    { "_op1_file_mkdir",         (uint32_t)op1_file_mkdir },
    { "_op1_tape_loop_get",      (uint32_t)op1_tape_loop_get },   /* tape services (kn_tapesvc.c) */
    { "_op1_tape_loop_set",      (uint32_t)op1_tape_loop_set },
    { "_op1_tape_track",         (uint32_t)op1_tape_track },
    { "_op1_tape_pos_get",       (uint32_t)op1_tape_pos_get },
    { "_op1_tape_pos_set",       (uint32_t)op1_tape_pos_set },
    { "_op1_tape_transport",     (uint32_t)op1_tape_transport },
    { "_op1_tape_stefan",        (uint32_t)op1_tape_stefan },
    { "_op1_tape_partner",       (uint32_t)op1_tape_partner },
    { "_op1_clipboard_info",     (uint32_t)op1_clipboard_info },
    { "_op1_clipboard_read",     (uint32_t)op1_clipboard_read },
    { "_op1_clipboard_write",    (uint32_t)op1_clipboard_write },
    { "_op1_clipboard_slot",     (uint32_t)op1_clipboard_slot },
    { "_op1_tape_switch",        (uint32_t)op1_tape_switch },  /* four tapes (kn_tapes.c) */
    { "_op1_tape_current",       (uint32_t)op1_tape_current },
    { "_op1_tape_bpm10",         (uint32_t)op1_tape_bpm10 },
    { "_op1_flash_free",         (uint32_t)op1_flash_free },
    { "_op1_note_source",     (uint32_t)op1_note_source },    /* MIDI and synth services (op1_feature_midi.h) */
    { "_op1_param_set",       (uint32_t)op1_param_set },
    { "_op1_midi_take_cc",    (uint32_t)op1_midi_take_cc },
    { "_op1_stock_seq_key",   (uint32_t)op1_stock_seq_key },
    { "_op1_tape_view_open",  (uint32_t)op1_tape_view_open },
    { "_op1_tape_view_close", (uint32_t)op1_tape_view_close },
    { "_op1_tape_view_enable", (uint32_t)op1_tape_view_enable },
    { "_op1_midi_rx_post",    (uint32_t)op1_midi_rx_post },   /* line clock (kn_midi.c, kn_input.c) */
    { "_op1_midi_usb_clocks", (uint32_t)op1_midi_usb_clocks },
    { "_op1_input_observe",   (uint32_t)op1_input_observe },
    { "_op1_bus_insert",      (uint32_t)op1_bus_insert },     /* the bus insert (op1_bus.h, kennel/kn_bus.c): channel strip */
    { "_op1_bus_insert_on",   (uint32_t)op1_bus_insert_on },
    { "_op1_bus_post",        (uint32_t)op1_bus_post },       /* the insert before or after the FX */
    { "_op1_bus_gate",        (uint32_t)op1_bus_gate },       /* the insert's idle gate */
    { "_op1_bus_mod_set",     (uint32_t)op1_bus_mod_set },    /* strip modulation from the quad / pond LFO */
    { "_op1_tape_insert",     (uint32_t)op1_tape_insert },    /* the tape-track insert (op1_bus.h, screens/usbtrack.c): tape strips */
    { "_op1_tape_insert_on",  (uint32_t)op1_tape_insert_on },
    { "_op1_tape_words",      (uint32_t)op1_tape_words },
    { "_op1_tape_changed",    (uint32_t)op1_tape_changed },
    { "_op1_tape_stereo",     (uint32_t)op1_tape_stereo },    /* stereo tape tracks (op1-stereo): tr_r and stereo in the block */
    { "_op1_switch",          (uint32_t)op1_switch },
    { "_op1_switch_on",       (uint32_t)op1_switch_on },
    { "_kn_switch_count",     (uint32_t)kn_switch_count },    /* the settings page's switch rows (screens/settings.c) */
    { "_kn_switch_label",     (uint32_t)kn_switch_label },
    { "_kn_switch_get",       (uint32_t)kn_switch_get },
    { "_kn_switch_set",       (uint32_t)kn_switch_set },
    { "_sf_text",             (uint32_t)sf_text },            /* the core's stroke-font text (kn_text.c, stroke_font.h SF_SHARED) */
    { "_kn_setting_core",     (uint32_t)kn_setting_core },    /* the settings page's rows (screens/settings.c, kn_setpage.h) */
    { "_kn_sp_pages",         (uint32_t)kn_sp_pages },
    { "_kn_sp_title",         (uint32_t)kn_sp_title },
    { "_kn_sp_row",           (uint32_t)kn_sp_row },
    { "_kn_sp_turn",          (uint32_t)kn_sp_turn },
    { "_kn_sp_push",          (uint32_t)kn_sp_push },
    { "_kn_sl_count",         (uint32_t)kn_sl_count },        /* the OPUS PLUGINS list (screens/settings.c) */
    { "_kn_sl_row",           (uint32_t)kn_sl_row },
    { "_kn_sl_turn",          (uint32_t)kn_sl_turn },
    { "_kn_sl_reset",         (uint32_t)kn_sl_reset },
    { "_kn_demo_draw",        (uint32_t)kn_demo_draw },       /* the settings page's DEMO page (screens/soon.c) */
    { "_kn_demo_turn",        (uint32_t)kn_demo_turn },
    { "_kn_demo_push",        (uint32_t)kn_demo_push },
    { "_op1_sampler_now",        (uint32_t)op1_sampler_now },   /* sampler tools (kn_sampler.c) */
    { "_op1_sampler_marker",     (uint32_t)op1_sampler_marker },
    { "_op1_sampler_set_marker", (uint32_t)op1_sampler_set_marker },
    { "_op1_sampler_commit",     (uint32_t)op1_sampler_commit },
    { "_op1_sampler_base_freq",  (uint32_t)op1_sampler_base_freq },
    { "_op1_sampler_set_base_freq", (uint32_t)op1_sampler_set_base_freq },
    { "_op1_sampler_job",        (uint32_t)op1_sampler_job },
    { "_op1_sampler_job_running", (uint32_t)op1_sampler_job_running },    { "_op1_clock_tm",           (uint32_t)op1_clock_tm },        /* the OP-1's clock (op1_plugin.h, kennel/kn_core.c) */
    /* facet3d (him_f3.c, him_f3_fill.c, him_f3_trace.c: the bridged pages and the screens draw with it; GUI thread only) */
    { "_f3_begin", (uint32_t)f3_begin },
    { "_f3_end", (uint32_t)f3_end },
    { "_f3_rotation", (uint32_t)f3_rotation },
    { "_f3_mul", (uint32_t)f3_mul },
    { "_f3_apply", (uint32_t)f3_apply },
    { "_f3_sphere", (uint32_t)f3_sphere },
    { "_f3_sphere_fill", (uint32_t)f3_sphere_fill },
    { "_f3_line", (uint32_t)f3_line },
    { "_f3_circle", (uint32_t)f3_circle },
    { "_f3_ring_ticks", (uint32_t)f3_ring_ticks },
    { "_f3_glyph", (uint32_t)f3_glyph },
    { "_f3_project", (uint32_t)f3_project },
    { "_f3_drawn", (uint32_t)f3_drawn },
    { "_f3_ink", (uint32_t)f3_ink },
    { "_f3_to_view", (uint32_t)f3_to_view },
    { "_f3_to_page", (uint32_t)f3_to_page },
    { "_f3_fill", (uint32_t)f3_fill },
    { "_f3_seg", (uint32_t)f3_seg },
    { "_f3_dot", (uint32_t)f3_dot },
    { "_f3_text", (uint32_t)f3_text },
    { "_f3_text_width", (uint32_t)f3_text_width },
    { "_f3_lines", (uint32_t)f3_lines },
    { "_f3_rect", (uint32_t)f3_rect },
    { "_f3_wave", (uint32_t)f3_wave },
    { "_f3_band", (uint32_t)f3_band },
    { "_f3_ellipse", (uint32_t)f3_ellipse },
    { "_f3_fill_alpha", (uint32_t)f3_fill_alpha },
    { "_f3_seg_width", (uint32_t)f3_seg_width },
    { "_f3_traces", (uint32_t)f3_traces },
    { "_f3_page_pixels", (uint32_t)&f3_page_pixels },
    { "_kn_pick_idx",         (uint32_t)&kn_pick_idx },       /* PICKER STEP for the settings page (kn_uisteps.h) */
    { "_pick_save",           (uint32_t)pick_save },
};
const int kn_export_count = sizeof kn_exports / sizeof kn_exports[0];
