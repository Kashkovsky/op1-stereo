/* Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * OUTATIME's time-circuit stamp: "MMMDDYYYYAPHHMM" (month, day, year, AM or PM, hour, minute), built from a row's
 * year and the OP-1's clock (op1_clock_tm: year, month 1..12, day, hour 0..23, minute, second). Our own code; the
 * layout is the owner's page (upstream's fields). Only the year differs per row; the rest is one clock. */
#ifndef OTA_CLOCK_H
#define OTA_CLOCK_H
#include <stdint.h>

#define OTA_STAMP_LEN 15
static inline void ota_two(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); }

/* the clock's part of the stamp (no year): 11 characters, MMMDD then AP then HHMM, and a NUL */
static inline void ota_clock_text(char out[12], const int32_t clk[6])
{
    static const char MON[12][4] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    const int mo = clk[1] >= 1 && clk[1] <= 12 ? clk[1] - 1 : 0, h = clk[3] < 0 ? 0 : clk[3] % 24;
    for (int i = 0; i < 3; i++)
        out[i] = MON[mo][i];
    ota_two(out + 3, clk[2] < 0 ? 0 : clk[2]);
    out[5] = h < 12 ? 'A' : 'P';
    out[6] = 'M';
    ota_two(out + 7, h % 12 ? h % 12 : 12);
    ota_two(out + 9, clk[4] < 0 ? 0 : clk[4]);
    out[11] = 0;
}

/* the whole stamp: MMMDD + YYYY + APHHMM */
static inline void ota_stamp(char out[OTA_STAMP_LEN + 1], int year, const char clock_text[12])
{
    for (int i = 0; i < 5; i++)
        out[i] = clock_text[i];
    out[5] = (char)('0' + year / 1000 % 10);
    out[6] = (char)('0' + year / 100 % 10);
    ota_two(out + 7, year % 100);
    for (int i = 5; i < 11; i++)
        out[4 + i] = clock_text[i];
    out[OTA_STAMP_LEN] = 0;
}
#endif
