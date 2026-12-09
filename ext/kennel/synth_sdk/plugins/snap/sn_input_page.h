/* SNAP's T2 page, INPUT (mockup docs/design/vocoder/mockups/t2_input.svg in the root project): the selected source,
 * INPUT GAIN (blue turns kennel's per-source trim, op1_input_gain_db),
 * a level meter with its clip mark, what SNAP's own real-time detector hears (note, cents, Hz), the fixed delay of
 * RANGE and how much of the sung input is voiced. Included by snap.c (reads sn_pub, snap.c's helpers and colours);
 * the vocoder (vox) has its own copy until the two are unified.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef SN_INPUT_PAGE_H
#define SN_INPUT_PAGE_H
/* R246's Ear (input source 4): kennel feeds input engines the tape's pre-fader mix (kennel/kn_input.c), shown as
 * TAPE in the stroke font, right-aligned on the row the other sources use. (Until 2026-11-09 it was R246's stock
 * font, which draws "tape" in capitals 1.7 x the row's height, its foot 5 px below the row and 4 px past x 300.) */
static void sn_tape_label(void *r) { sn_text(r, 300, 15, 1229, "TAPE", 1024, sn_grey, 2); }
static int32_t sn_meter;                      /* eased level, px */
static int32_t sn_clip_frames;
static void sn_input_init(void *scr) { (void)scr; sn_meter = 18; sn_clip_frames = 0; }
static void sn_input_update(void *scr, int dt)
{
    op1_screen_draw(scr, dt);
    void *r = op1_raster();
    static const char *const src[4] = { "MIC", "LINE", "RADIO", "USB" };
    const uint32_t so = SN_SOURCE;
    char buf[32];
    sn_text(r, 18, 12, 1450, "INPUT", 1100, sn_white, 0);
    if (so == 4) sn_tape_label(r);                                       /* Ear: the core feeds the tape's mix */
    else sn_text(r, 300, 15, 1229, so < 4 ? src[so] : "-", 1024, sn_grey, 2);
    /* INPUT GAIN (blue turns it, kennel/kn_input.c): blue label and the value in dB, centred over the meter */
    {
        const int db = op1_input_gain_db();
        char *o = buf;
        if (db > 0) *o++ = '+';
        o = sn_num(o, db); sn_put(o, " DB");
        const int32_t wl = sn_tw("GAIN", 1229) + 10 * 1229, x0 = (160 << 10) - (wl + sn_tw(buf, 1229)) / 2;
        sq_text(r, x0, 15 << 10, 1229, "GAIN", 1024, sn_blue);
        sq_text(r, x0 + wl, 15 << 10, 1229, buf, 1024, sn_white);
    }
    /* level: -60..0 dBFS over x 18..250 (the clip mark); red to the end while a clip is recent */
    const int32_t pk = sn_pub.peak;
    int32_t x = 18;
    if (pk > 32) {
        const int32_t l = sn_log2q16((uint32_t)pk) - (15 << 16);          /* log2 of the peak / full scale, Q16 */
        x = 250 + ((l * 23) >> 16);                                      /* 6.02 dB per octave, 3.87 px per dB */
        if (x < 18) x = 18;
        if (x > 250) x = 250;
    }
    sn_meter = x > sn_meter ? x : sn_meter - ((sn_meter - x + 3) >> 2);
    if (sn_pub.clip < 4) sn_clip_frames = 40; else if (sn_clip_frames) sn_clip_frames--;
    sq_line(r, 18 << 10, 40 << 10, 302 << 10, 40 << 10, 8 << 10, sn_dark);
    if (sn_meter > 18) sq_line(r, 18 << 10, 40 << 10, sn_meter << 10, 40 << 10, 8 << 10, sn_green);
    if (sn_clip_frames) sq_line(r, 252 << 10, 40 << 10, 302 << 10, 40 << 10, 8 << 10, sn_red);
    sq_line(r, 250 << 10, 34 << 10, 250 << 10, 46 << 10, 2 << 10, sn_red);
    sn_text(r, 18, 52, 1024, "LEVEL", 1024, sn_grey, 0);
    sn_text(r, 250, 52, 1024, "CLIP", 1024, sn_red, 1);
    /* what the detector hears */
    const int32_t per = sn_pub.per;
    if (sn_pub.voiced && per > 0) {
        const int32_t c = sn_pub.in_c, note = (c + 800) / 1600, ct = (c - note * 1600 + (c >= note * 1600 ? 8 : -8)) / 16;
        char *o = sn_put(buf, sn_names[note % 12]);
        sn_num(o, note / 12 - 2);                                        /* the OP-1's naming: 60 = C3 */
        sn_text(r, 160, 72, 3277, buf, 1600, sn_green, 1);
        o = buf; *o++ = ct < 0 ? '-' : '+'; o = sn_num(o, sn_abs(ct)); o = sn_put(o, " CENTS  ");
        o = sn_num(o, (112896000 / per + 5) / 10); sn_put(o, " HZ");     /* 44,100 x 256 x 10 / period */
        sn_text(r, 160, 108, 1229, buf, 1024, sn_white, 1);
    } else {
        sn_text(r, 160, 72, 3277, "--", 1600, sn_grey, 1);
        sn_text(r, 160, 108, 1229, sn_pub.gated ? "NO PITCH" : "SING ONE NOTE", 1024, sn_grey, 1);
    }
    char *o = sn_put(buf, "DELAY ");
    o = sn_num(o, (sn_delay[sn_pub.range < 0 || sn_pub.range > 2 ? 1 : sn_pub.range] * 100 / 441 + 5) / 10);
    sn_put(o, " MS");
    sn_text(r, 18, 128, 1024, buf, 1024, sn_grey, 0);
    o = sn_put(buf, "VOICED ");
    o = sn_num(o, sn_pub.vpct >> 8);
    sn_put(o, "%");
    sn_text(r, 302, 128, 1024, buf, 1024, sn_grey, 2);
}
#endif
