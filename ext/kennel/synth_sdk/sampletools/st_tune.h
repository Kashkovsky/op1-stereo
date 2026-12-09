/* st_tune.h - manual tuning of the synth sampler's base frequency (sampletools): integer maths on the IEEE double
 * bits the patch stores, no float, no libm. Header only (static), shared by sampletools.c and harness/st_tune_test.c.
 * Cents are positive for a HIGHER sound: base_freq scales by 2^(-cents/1200), because a key plays the sample at the
 * speed key_freq / base_freq. A semitone is 100 cents, so semitone and cent steps are one integer offset and compose
 * exactly; an offset of 0 gives the starting value back bit for bit.
 * Range: 1 Hz <= base_freq < 65536 Hz (double exponent field 1023..1038); outside it st_tune_apply refuses.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef ST_TUNE_H
#define ST_TUNE_H
#include <stdint.h>

#define ST_TUNE_MAX_CENTS 100000     /* sanity bound on the offset; the 1 Hz .. 65536 Hz range bites first */

/* 2^(i/12) and 2^(j/1200) in Q30 */
static const uint32_t st_tune_t12[12] = {
    1073741824U, 1137589835U, 1205234447U, 1276901417U, 1352829926U, 1433273380U,
    1518500250U, 1608794974U, 1704458901U, 1805811301U, 1913190429U, 2026954652U,
};
static const uint32_t st_tune_t100[100] = {
    1073741824U, 1074362221U, 1074982976U, 1075604090U, 1076225563U, 1076847394U,
    1077469586U, 1078092136U, 1078715047U, 1079338317U, 1079961947U, 1080585938U,
    1081210289U, 1081835001U, 1082460074U, 1083085508U, 1083711303U, 1084337460U,
    1084963979U, 1085590860U, 1086218103U, 1086845708U, 1087473676U, 1088102007U,
    1088730701U, 1089359758U, 1089989179U, 1090618963U, 1091249112U, 1091879624U,
    1092510500U, 1093141742U, 1093773347U, 1094405318U, 1095037654U, 1095670355U,
    1096303422U, 1096936855U, 1097570653U, 1098204818U, 1098839349U, 1099474247U,
    1100109512U, 1100745144U, 1101381143U, 1102017509U, 1102654243U, 1103291345U,
    1103928816U, 1104566654U, 1105204861U, 1105843437U, 1106482382U, 1107121695U,
    1107761379U, 1108401432U, 1109041854U, 1109682647U, 1110323810U, 1110965344U,
    1111607248U, 1112249523U, 1112892169U, 1113535186U, 1114178575U, 1114822336U,
    1115466468U, 1116110973U, 1116755850U, 1117401100U, 1118046723U, 1118692719U,
    1119339088U, 1119985830U, 1120632946U, 1121280436U, 1121928300U, 1122576538U,
    1123225151U, 1123874139U, 1124523502U, 1125173240U, 1125823353U, 1126473842U,
    1127124707U, 1127775947U, 1128427564U, 1129079558U, 1129731928U, 1130384676U,
    1131037800U, 1131691302U, 1132345181U, 1132999438U, 1133654074U, 1134309087U,
    1134964479U, 1135620249U, 1136276399U, 1136932927U,
};

/* The float of the double bits (normal, positive; truncates). 0 when out of float range. */
static inline uint32_t st_tune_f32(const uint32_t d[2])
{
    int e = (int)((d[1] >> 20) & 0x7FF) - 1023 + 127;
    if (e <= 0 || e >= 255 || (d[1] >> 31)) return 0;
    return (uint32_t)e << 23 | (d[1] & 0xFFFFF) << 3 | d[0] >> 29;
}

/* out = base * 2^(-cents/1200) as double bits. 0 ok, -1 the base or the result is outside 1 Hz .. 65536 Hz. */
static inline int st_tune_apply(const uint32_t base[2], int32_t cents, uint32_t out[2])
{
    int e = (int)((base[1] >> 20) & 0x7FF);
    if ((base[1] >> 31) || e < 1023 || e > 1038) return -1;
    if (cents == 0) { out[0] = base[0]; out[1] = base[1]; return 0; }
    if (cents > ST_TUNE_MAX_CENTS || cents < -ST_TUNE_MAX_CENTS) return -1;
    int32_t k = -cents, q = k / 1200, r = k - q * 1200;
    if (r < 0) { r += 1200; q--; }                                /* k = 1200 q + r, r 0..1199 */
    uint64_t m = ((uint64_t)st_tune_t12[r / 100] * st_tune_t100[r % 100] + (1U << 29)) >> 30;   /* Q30, 1 .. 2 */
    uint64_t mant = (uint64_t)1 << 52 | (uint64_t)(base[1] & 0xFFFFF) << 32 | base[0];
    uint64_t prod = (mant >> 21) * m;                             /* 32 bit x 31 bit, top bit 61 or 62 */
    int p = prod >> 62 ? 62 : 61;
    e += q + (p - 61);
    if (e < 1023 || e > 1038) return -1;
    uint64_t m53 = (prod + ((uint64_t)1 << (p - 53))) >> (p - 52);   /* round to nearest */
    if (m53 >> 53) { m53 >>= 1; e++; if (e > 1038) return -1; }
    out[0] = (uint32_t)m53;
    out[1] = (uint32_t)(m53 >> 32 & 0xFFFFF) | (uint32_t)e << 20;
    return 0;
}
#endif
