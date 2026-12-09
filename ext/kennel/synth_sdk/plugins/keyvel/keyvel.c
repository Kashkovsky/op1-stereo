/* "keyvel": key velocity from the accelerometer, as the OP-1 Field does it. The harder a key hits the case, the
 * bigger the spike the ADXL345 sees; the note gets a velocity from that spike (keyvel_core.h has the estimator).
 *
 * The chip (TWI 0x53, 400 kHz) is set up by R246 for 100 Hz (BW_RATE 0x0A) and read by R246 every 10 audio blocks
 * (69 Hz) into 0x01DFF338, which the audio graph copies to 0xFF801054 each block for its users: the element LFO's
 * G-force, the sketch sequencer and Aether. While VELOCITY is on this file takes that path over:
 *   - R246's own poll is stopped through its gate byte 0x018C23BE (xyz_request returns while it is non-zero; xyz_init
 *     clears it at boot), the chip goes to 800 Hz (BW_RATE 0x0D; same range and format, so the same scale),
 *   - the feature tick (audio interrupt, each block) queues one 6-byte read at a time (never more than one in flight;
 *     R246's queue holds 128 and asserts when full),
 *   - each sample (TWI interrupt) goes through kv_sample; every 10 samples the tilt copy (a 10-sample mean, held over
 *     key strikes) is written to 0x01DFF338, the word R246's own read used to fill, at R246's own pace.
 * Off (the default) or the file missing: R246's own poll at 100 Hz, nothing read here, the stock velocity 127.
 * Switching off waits for the read in flight, writes BW_RATE 0x0A back and opens the gate again.
 * A key-down holds the tilt copy at once, waits 6 ms (KV_WAIT, 4 samples) for the strike, and estimates
 * it with the key's gain. Calibration (the monitor's key velocity page writes kv_d.cmd): one medium press per key, the
 * gains go to setting keyvel.cal (main loop, OP1_EV_SERVICE); a reset writes "-" (the default gains).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "../../op1_feature.h"
#include "../../op1_keyvel.h"
#include "keyvel_core.h"

#define KV_ADDR      0x53
#define KV_BW_FAST   0x0D               /* 800 Hz (the most the ADXL345 supports at 400 kHz TWI) */
#define KV_BW_STOCK  0x0A               /* 100 Hz, R246's xyz_init value */
#define KV_STALL     64                 /* blocks without an answer: the read is given up (counted as an error) */

typedef void (*kv_cb_t)(const uint8_t *buf, void *user);
#define KV_WAIT_CYC  7000000u         /* the wait gives up after 17.5 ms at 400 MHz (its 4 samples are 5.8 ms) */

#ifdef OP1_HOST
extern uint8_t host_xyz_gate;
extern int16_t host_xyz[3];
int host_twi_reg_read(int addr, int reg, int len, kv_cb_t cb, void *user);
int host_twi_write(int addr, int len, const uint8_t *data, void *cb);
uint32_t host_cycles(void);
#define XYZ_GATE     host_xyz_gate
#define XYZ_SAMPLE   host_xyz
#define TWI_READ     host_twi_reg_read
#define TWI_WRITE    host_twi_write
#define CYCLES_NOW() host_cycles()
#else
#define XYZ_GATE     (*(volatile uint8_t *)0x018C23BE)                    /* R246 xyz_request's gate */
#define XYZ_SAMPLE   ((volatile int16_t *)0x01DFF338)                      /* R246 xyz_sample X, Y, Z */
#define TWI_READ     ((int (*)(int, int, int, kv_cb_t, void *))0x01A69238) /* twi_queue_reg_read(addr, reg, n, cb, user) */
#define TWI_WRITE    ((int (*)(int, int, const uint8_t *, void *))0x01A69024)   /* twi_queue_write(addr, n, data, 0) */
static inline uint32_t CYCLES_NOW(void) { uint32_t c; __asm__ volatile ("%0 = CYCLES;" : "=d"(c)); return c; }
#endif

static kv_state kv;
static op1_keyvel_diag kv_d;
static kv_settings kv_set = { 8, 1, 16 };
static kv_cal kv_c;
static volatile uint8_t kv_save;        /* a calibration run finished (KeyHandler): save the gains (main loop) */
static volatile uint8_t kv_want;        /* the setting (main loop) */
static volatile uint8_t kv_active;      /* fast sampling runs (tick) */
static volatile uint8_t kv_inflight;    /* reads queued and not answered (0 / 1) */
static uint8_t kv_off_pending;          /* switching off: waiting for the read in flight */
static uint32_t kv_issued;              /* block count of the read in flight */
static volatile uint32_t kv_blocks;
static volatile uint32_t kv_last_blk;   /* block of the last answer */
static uint8_t kv_bw[2] = { 0x2C, KV_BW_FAST };

static void kv_data_cb(const uint8_t *b, void *user)
{
    (void)user;
    kv_inflight = 0;
    if (!b) { kv_d.errors++; return; }
    kv_last_blk = kv_blocks;
    kv_sample(&kv, (int16_t)(b[0] | b[1] << 8), (int16_t)(b[2] | b[3] << 8), (int16_t)(b[4] | b[5] << 8));
    if (kv.pub_ready && kv_active) {
        for (int i = 0; i < 3; i++) { XYZ_SAMPLE[i] = kv.pub[i]; kv_d.tilt[i] = kv.pub[i]; }
        kv.pub_ready = 0;
    }
}
static void kv_id_cb(const uint8_t *b, void *user) { (void)user; kv_d.devid = b ? b[0] : 0; }

/* audio interrupt, every block */
static void kv_tick(const op1_beat_t *beat)
{
    (void)beat;
    kv_blocks++;
    if (kv_inflight && kv_blocks - kv_issued > KV_STALL) { kv_inflight = 0; kv_d.errors++; }   /* lost answer */
    if (kv_want && !kv_active) {                                          /* on: stop R246's poll, 800 Hz, read the id */
        XYZ_GATE = 1;
        kv_bw[1] = KV_BW_FAST;
        TWI_WRITE(KV_ADDR, 2, kv_bw, 0);
        TWI_READ(KV_ADDR, 0x00, 1, kv_id_cb, 0);
        kv_reset(&kv, &kv_d);
        kv_d.rate = KV_BW_FAST;
        kv_active = 1; kv_off_pending = 0;
        kv_d.on = 1;
    }
    if (!kv_active) return;
    if (!kv_want) kv_off_pending = 1;
    if (kv_off_pending) {                                                 /* off: once nothing is in flight */
        if (kv_inflight) return;
        kv_bw[1] = KV_BW_STOCK;
        TWI_WRITE(KV_ADDR, 2, kv_bw, 0);
        kv_active = 0; kv_off_pending = 0;
        kv_d.on = 0; kv_d.rate = KV_BW_STOCK;
        XYZ_GATE = 0;                                                     /* R246 reads again (after the write: queue order) */
        return;
    }
    if (kv_inflight) return;
    kv_inflight = 1; kv_issued = kv_blocks;
    TWI_READ(KV_ADDR, 0x32, 6, kv_data_cb, 0);
}

/* KeyHandler thread: a keyboard key-down */
static int kv_velocity(int key, int velocity)
{
    if (!kv_active || kv.n == 0 || kv_blocks - kv_last_blk > 20) return velocity;   /* not running, or no fresh samples */
    const uint32_t n0 = kv.n;
    kv_keydown(&kv);                                                      /* hold the tilt copy before the strike */
    const uint32_t c0 = CYCLES_NOW();                                     /* WAIT: the strike's samples arrive */
    while (kv.n - n0 < KV_WAIT && CYCLES_NOW() - c0 < KV_WAIT_CYC) { }   /* kv.n is volatile */
    const int v = kv_estimate(&kv, n0, key, &kv_set, kv_gain(&kv_c, key));
    if (kv_c.running && kv_cal_add(&kv_c, key, kv.last_x)) kv_save = 1;
    kv_d.cal = kv_c.running ? 1 : kv_c.have ? 2 : 0; kv_d.cal_n = kv_c.n;
    return v;
}

/* main loop: the monitor's commands, saving the gains */
static void kv_service(void)
{
    const uint8_t cmd = kv_d.cmd;
    if (cmd) {
        kv_d.cmd = 0;
        if (cmd == OP1_KV_CMD_CAL) kv_cal_start(&kv_c);
        else if (cmd == OP1_KV_CMD_RESET) {
            if (kv_c.running) kv_c.running = 0;
            else if (kv_c.have) { kv_cal_clear(&kv_c); op1_setting_set_str("keyvel", "cal", "-"); }
        }
    }
    if (kv_save) {
        kv_save = 0;
        char h[KV_CAL_HEX + 1];
        kv_cal_encode(&kv_c, h);
        op1_setting_set_str("keyvel", "cal", h);
    }
    kv_d.cal = kv_c.running ? 1 : kv_c.have ? 2 : 0; kv_d.cal_n = kv_c.n;
}

static void kv_read_settings(void)
{
    kv_set.sens = (int)op1_setting_value("keyvel", "sens");
    kv_set.curve = (int)op1_setting_value("keyvel", "curve");
    kv_set.floor_v = (int)op1_setting_value("keyvel", "floor");
    kv_d.sens = (uint8_t)kv_set.sens; kv_d.curve = (uint8_t)kv_set.curve;
    kv_d.floor_v = (uint8_t)kv_set.floor_v;
    const int on = op1_setting_value("keyvel", "on") != 0;
    op1_key_velocity.fn = on ? kv_velocity : 0;
    kv_want = (uint8_t)on;
}

static void kv_event(int id, int32_t arg)
{
    (void)arg;
    if (id == OP1_EV_BOOT_DONE) {
        kv_diag_clear(&kv_d);
        kv_d.rate = KV_BW_STOCK;
        op1_key_velocity.diag = &kv_d;
        char h[KV_CAL_HEX + 2];
        if (op1_setting_get_str("keyvel", "cal", h, sizeof h) == KV_CAL_HEX) kv_cal_decode(&kv_c, h);
        kv_read_settings();
        kv_service();
    } else if (id == OP1_EV_SETTING)
        kv_read_settings();
    else if (id == OP1_EV_SERVICE)
        kv_service();
}

const op1_feature_t FEATURE_keyvel = { .api = OP1_FEATURE_API, .priority = 1000, .name = "keyvel",
                                       .tick = kv_tick, .event = kv_event };
