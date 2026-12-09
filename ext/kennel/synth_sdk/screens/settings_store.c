/* Saved settings of the clock pages, kept in the core (docs/feature-hooks.md "Clock pages"): the USB out page (T2)
 * and the settings page (T3) are features that may ship as files, but what they set must apply at boot whether or
 * not the page is there. Rows in the DB table op1rsettings (key, val): 'usbtracks' 0 / 1 / 2 (master, + tracks pre, + tracks post fader), 'countin' 0..2 (index
 * into 4 / 8 / 16 beats), 'click' 0..2 (metronome sound TONE / TICK / WOOD, 2026-11-07), 'clickfx' 0 / 1 (1: the click goes through the master FX, 2026-11-08; kennel/kn_tape.c), 'pickstep' 0..2 (PICKER STEP: 1 / 2 / 4 detents a row in R246's mode-8 lists, 2026-11-17; absent = 2, stock). Loaded here at USB start / screen load; the pages call the save functions on a change
 * (KeyHandler thread). Moved out of screens/usbout.c and screens/settings.c (op1r-src 175ca8c); rows unchanged.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#include "../op1_synth.h"

extern uint8_t ci_beats, ci_click, ci_click_fx;                 /* tape/countin.c, kennel/kn_tape.c */
uint8_t kn_pick_idx = 2;                                        /* PICKER STEP, key 'pickstep': 0 / 1 / 2 = 1 / 2 / 4 detents a row (kn_uisteps.h; 2 = stock) */
static const uint8_t ss_beats[3] = { 4, 8, 16 };

#ifdef OP1_HOST
int usbout_host_saved, settings_host_saved = -1;
int usbout_load(void) { return usbout_host_saved; }
void usbout_save(int v) { usbout_host_saved = v; }
int click_host_saved = -1, clickfx_host_saved = -1, pick_host_saved = -1;
void countin_load(void) { if (settings_host_saved >= 0) ci_beats = ss_beats[settings_host_saved]; if (click_host_saved >= 0) ci_click = (uint8_t)click_host_saved; if (clickfx_host_saved >= 0) ci_click_fx = (uint8_t)clickfx_host_saved; if (pick_host_saved >= 0) kn_pick_idx = (uint8_t)pick_host_saved; }
static int ss_pending = -1, ck_pending = -1, cf_pending = -1, pk_pending = -1;
void countin_save(int idx) { ss_pending = idx; }                 /* written by settings_flush */
void pick_save(int v) { pk_pending = v; }
void click_save(int v) { ck_pending = v; }
void clickfx_save(int v) { cf_pending = v; }
void settings_flush(void) { if (ss_pending >= 0) { settings_host_saved = ss_pending; ss_pending = -1; } if (ck_pending >= 0) { click_host_saved = ck_pending; ck_pending = -1; } if (cf_pending >= 0) { clickfx_host_saved = cf_pending; cf_pending = -1; } if (pk_pending >= 0) { pick_host_saved = pk_pending; pk_pending = -1; } }
#else
#define DB_HANDLE ((void *(*)(void))0x0196DD44)
#define DB_GET    ((void (*)(void *, void *, const char *))0x0196FBD0)
typedef struct { uint32_t alloc; union { char buf[16]; char *ptr; } u; uint32_t size, cap; uint32_t pad; } ss_dstr;
static const char SS_CREATE[] = "CREATE TABLE IF NOT EXISTS op1rsettings (key TEXT PRIMARY KEY, val INTEGER NOT NULL)";
/* The table, made once without db2::exec: that asserts on any error, and a CREATE needs free pages, so a full
 * flash on the first boot asserted before the UI on every boot (op1r b5a94c2). Without it: defaults, nothing saved
 * (db2's get asserts on a missing table too). */
static volatile uint8_t ss_made;
static int ss_table(void *db)
{
    if (!ss_made && !op1_db_write(db, SS_CREATE)) ss_made = 1;
    return ss_made;
}
static char ss_get(const char *q)                               /* first char of the value, 0 if no row */
{
    void *db = DB_HANDLE();
    if (!ss_table(db)) return 0;
    ss_dstr s = { 0 };
    DB_GET(&s, db, q);
    const char *p = s.cap > 15 ? s.u.ptr : s.u.buf;             /* (heap copy for long strings, not freed: 1 char) */
    return s.size ? p[0] : 0;
}
/* at USB start (boot, after the DB is up; also when USB restarts after disk mode): screens/usbtrack.c */
int usbout_load(void)                                           /* 0 master, 1 + tracks pre, 2 + tracks post; else 0 */
{
    char c = ss_get("SELECT val FROM op1rsettings WHERE key='usbtracks'");
    return c >= '0' && c <= '2' ? c - '0' : 0;
}
void usbout_save(int v)
{
    void *db = DB_HANDLE();
    if (!ss_table(db)) return;
    op1_db_write(db, v == 2 ? "INSERT OR REPLACE INTO op1rsettings VALUES ('usbtracks',2)"
              : v == 1 ? "INSERT OR REPLACE INTO op1rsettings VALUES ('usbtracks',1)"
                       : "INSERT OR REPLACE INTO op1rsettings VALUES ('usbtracks',0)");
}
void countin_load(void)                                         /* boot, screen load (dispatcher.c) */
{
    char c = ss_get("SELECT val FROM op1rsettings WHERE key='countin'");
    if (c >= '0' && c <= '2') ci_beats = ss_beats[c - '0'];
    c = ss_get("SELECT val FROM op1rsettings WHERE key='click'");
    if (c >= '0' && c <= '2') ci_click = (uint8_t)(c - '0');
    c = ss_get("SELECT val FROM op1rsettings WHERE key='clickfx'");
    ci_click_fx = c == '1';
    c = ss_get("SELECT val FROM op1rsettings WHERE key='pickstep'");
    if (c >= '0' && c <= '2') kn_pick_idx = (uint8_t)(c - '0');
}
static int ss_pending = -1, ck_pending = -1, cf_pending = -1, pk_pending = -1;
void pick_save(int v) { pk_pending = v; }
void countin_save(int idx) { ss_pending = idx; }               /* per detent: only noted; settings_flush writes it */
void click_save(int v) { ck_pending = v; }
void clickfx_save(int v) { cf_pending = v; }
void settings_flush(void)                                     /* KeyHandler, at the next key event (op1r 45) */
{
    if (ss_pending < 0 && ck_pending < 0 && cf_pending < 0 && pk_pending < 0) return;
    void *db = DB_HANDLE();
    int ok = ss_table(db);                                      /* (full flash: nothing is written, no assert) */
    if (ss_pending >= 0) {
        static char q[] = "INSERT OR REPLACE INTO op1rsettings VALUES ('countin',0)";
        q[sizeof q - 3] = (char)('0' + ss_pending);
        ss_pending = -1;
        if (ok) op1_db_write(db, q);
    }
    if (ck_pending >= 0) {
        static char q[] = "INSERT OR REPLACE INTO op1rsettings VALUES ('click',0)";
        q[sizeof q - 3] = (char)('0' + ck_pending);
        ck_pending = -1;
        if (ok) op1_db_write(db, q);
    }
    if (cf_pending >= 0) {
        if (ok) op1_db_write(db, cf_pending ? "INSERT OR REPLACE INTO op1rsettings VALUES ('clickfx',1)"
                               : "INSERT OR REPLACE INTO op1rsettings VALUES ('clickfx',0)");
        cf_pending = -1;
    }
    if (pk_pending >= 0) {
        static char q[] = "INSERT OR REPLACE INTO op1rsettings VALUES ('pickstep',0)";
        q[sizeof q - 3] = (char)('0' + pk_pending);
        pk_pending = -1;
        if (ok) op1_db_write(db, q);
    }
}
#endif
