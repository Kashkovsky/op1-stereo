/* Strum's string player: plays one note of the sample bank (strum_samples.h) at any pitch.
 *
 * A note is two 4-bit IMA ADPCM streams: the attack at 44.1 kHz and the body at 22.05 kHz. Together they make the
 * note's 44.1 kHz timeline: attack samples, then STRUM_XFADE samples where the attack crossfades into the body, then
 * the body upsampled 2x by the fixed midpoint filter (-1, 9, 9, -1) / 16. Each render call produces the stretch of
 * timeline it needs, in order (the streams only decode forward), into a buffer, and reads it at the pitch step (Q16)
 * with linear interpolation: the timeline is already 2x oversampled, and a guitar note stays within a couple of
 * semitones of its sample.
 *
 * Level: a Q15 gain that ramps linearly over each render call to its target, so plucks, damping and the fade of a
 * replaced note never click. A voice has STRUM_PLAYERS players: one per string and spares for notes that fade out
 * when their string is plucked again.
 *
 * Audio path rules (op1_plugin.h): integers only, no division per sample, no libc. The hot loops run in Blackfin assembly
 * (strum_dsp.S), bit for bit the C here; strum_tables() is a no-op kept for callers (the decoder tables are constant).
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 */
#ifndef STRUM_PLAYER_H
#define STRUM_PLAYER_H
#include <stdint.h>
#include "strum_samples.h"
#if STRUM_XFADE != 128 || (STRUM_ATTACK & 1)
#error "strum_render assumes a 128-sample crossfade and an even attack"
#endif

#ifndef STRUM_BANK
extern const uint8_t strum_bank[];            /* strum_data.S: strum_samples.bin */
#define STRUM_BANK strum_bank
#endif

#define STRUM_STRINGS 6
#define STRUM_PLAYERS 8                         /* six strings + two fading notes */
#define STRUM_NONE    0xFF
#define STRUM_MAX_STEP (4u << 16)               /* pitch ratio cap: two octaves up */
#define STRUM_BUF     (128 * 4 + 8)             /* timeline samples one 128-sample call can need */

typedef struct {
    const uint8_t *src;     /* the byte holding the next nibble */
    uint32_t left;          /* samples not decoded yet */
    int16_t pred;
    uint8_t idx, hi;        /* step index; hi: the next nibble is the high one */
} strum_adpcm_t;

typedef struct {
    strum_adpcm_t att, body;
    int16_t ring[4];        /* body samples j-1 .. j+2 around the next timeline pair */
    int16_t tl_prev[2];     /* timeline samples tl_next - 2, tl_next - 1 */
    int32_t tl_next;        /* next timeline sample to produce */
    uint32_t pos;           /* Q16 position on the timeline (notes are shorter than 65536 samples) */
    uint32_t step;          /* Q16 per output sample */
    uint32_t end;           /* timeline length in samples */
    int32_t gain, target;   /* Q15 */
    uint8_t active, string; /* string: 0..5, or STRUM_NONE once it fades for a new pluck */
    uint32_t step0;         /* step without the bend: strum_bend_all bends every ringing note alike */
} strum_player_t;

typedef struct {
    strum_player_t p[STRUM_PLAYERS];
} strum_strings_t;

static const int16_t strum_ima_steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767 };
static const int8_t strum_ima_index[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

/* 2^(k/12) in Q16 for k = -24..24 */
static const uint32_t strum_semis_q16[49] = {
    16384, 17358, 18390, 19484, 20643, 21870, 23170, 24548, 26008, 27554, 29193, 30929,
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858,
    65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715,
    131072, 138866, 147123, 155872, 165140, 174960, 185364, 196386, 208064, 220436, 233544, 247431,
    262144 };

/* the IMA step as two tables over (index, code): the signed difference and the next index. Constant data (written out
 * from strum_ima_steps / strum_ima_index; strum_test.c checks every entry against them): building them in the first
 * note-on cost ~45k packets in that block. */
static const int32_t strum_dtab[89 * 16] = {
    0, 1, 3, 4, 7, 8, 10, 11, 0, -1, -3, -4, -7, -8, -10, -11,
    1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15,
    1, 3, 5, 7, 10, 12, 14, 16, -1, -3, -5, -7, -10, -12, -14, -16,
    1, 3, 6, 8, 11, 13, 16, 18, -1, -3, -6, -8, -11, -13, -16, -18,
    1, 3, 6, 8, 12, 14, 17, 19, -1, -3, -6, -8, -12, -14, -17, -19,
    1, 4, 7, 10, 13, 16, 19, 22, -1, -4, -7, -10, -13, -16, -19, -22,
    1, 4, 7, 10, 14, 17, 20, 23, -1, -4, -7, -10, -14, -17, -20, -23,
    1, 4, 8, 11, 15, 18, 22, 25, -1, -4, -8, -11, -15, -18, -22, -25,
    2, 6, 10, 14, 18, 22, 26, 30, -2, -6, -10, -14, -18, -22, -26, -30,
    2, 6, 10, 14, 19, 23, 27, 31, -2, -6, -10, -14, -19, -23, -27, -31,
    2, 6, 11, 15, 21, 25, 30, 34, -2, -6, -11, -15, -21, -25, -30, -34,
    2, 7, 12, 17, 23, 28, 33, 38, -2, -7, -12, -17, -23, -28, -33, -38,
    2, 7, 13, 18, 25, 30, 36, 41, -2, -7, -13, -18, -25, -30, -36, -41,
    3, 9, 15, 21, 28, 34, 40, 46, -3, -9, -15, -21, -28, -34, -40, -46,
    3, 10, 17, 24, 31, 38, 45, 52, -3, -10, -17, -24, -31, -38, -45, -52,
    3, 10, 18, 25, 34, 41, 49, 56, -3, -10, -18, -25, -34, -41, -49, -56,
    4, 12, 21, 29, 38, 46, 55, 63, -4, -12, -21, -29, -38, -46, -55, -63,
    4, 13, 22, 31, 41, 50, 59, 68, -4, -13, -22, -31, -41, -50, -59, -68,
    5, 15, 25, 35, 46, 56, 66, 76, -5, -15, -25, -35, -46, -56, -66, -76,
    5, 16, 27, 38, 50, 61, 72, 83, -5, -16, -27, -38, -50, -61, -72, -83,
    6, 18, 31, 43, 56, 68, 81, 93, -6, -18, -31, -43, -56, -68, -81, -93,
    6, 19, 33, 46, 61, 74, 88, 101, -6, -19, -33, -46, -61, -74, -88, -101,
    7, 22, 37, 52, 67, 82, 97, 112, -7, -22, -37, -52, -67, -82, -97, -112,
    8, 24, 41, 57, 74, 90, 107, 123, -8, -24, -41, -57, -74, -90, -107, -123,
    9, 27, 45, 63, 82, 100, 118, 136, -9, -27, -45, -63, -82, -100, -118, -136,
    10, 30, 50, 70, 90, 110, 130, 150, -10, -30, -50, -70, -90, -110, -130, -150,
    11, 33, 55, 77, 99, 121, 143, 165, -11, -33, -55, -77, -99, -121, -143, -165,
    12, 36, 60, 84, 109, 133, 157, 181, -12, -36, -60, -84, -109, -133, -157, -181,
    13, 39, 66, 92, 120, 146, 173, 199, -13, -39, -66, -92, -120, -146, -173, -199,
    14, 43, 73, 102, 132, 161, 191, 220, -14, -43, -73, -102, -132, -161, -191, -220,
    16, 48, 81, 113, 146, 178, 211, 243, -16, -48, -81, -113, -146, -178, -211, -243,
    17, 52, 88, 123, 160, 195, 231, 266, -17, -52, -88, -123, -160, -195, -231, -266,
    19, 58, 97, 136, 176, 215, 254, 293, -19, -58, -97, -136, -176, -215, -254, -293,
    21, 64, 107, 150, 194, 237, 280, 323, -21, -64, -107, -150, -194, -237, -280, -323,
    23, 70, 118, 165, 213, 260, 308, 355, -23, -70, -118, -165, -213, -260, -308, -355,
    26, 78, 130, 182, 235, 287, 339, 391, -26, -78, -130, -182, -235, -287, -339, -391,
    28, 85, 143, 200, 258, 315, 373, 430, -28, -85, -143, -200, -258, -315, -373, -430,
    31, 94, 157, 220, 284, 347, 410, 473, -31, -94, -157, -220, -284, -347, -410, -473,
    34, 103, 173, 242, 313, 382, 452, 521, -34, -103, -173, -242, -313, -382, -452, -521,
    38, 114, 191, 267, 345, 421, 498, 574, -38, -114, -191, -267, -345, -421, -498, -574,
    42, 126, 210, 294, 379, 463, 547, 631, -42, -126, -210, -294, -379, -463, -547, -631,
    46, 138, 231, 323, 417, 509, 602, 694, -46, -138, -231, -323, -417, -509, -602, -694,
    51, 153, 255, 357, 459, 561, 663, 765, -51, -153, -255, -357, -459, -561, -663, -765,
    56, 168, 280, 392, 505, 617, 729, 841, -56, -168, -280, -392, -505, -617, -729, -841,
    61, 184, 308, 431, 555, 678, 802, 925, -61, -184, -308, -431, -555, -678, -802, -925,
    68, 204, 340, 476, 612, 748, 884, 1020, -68, -204, -340, -476, -612, -748, -884, -1020,
    74, 223, 373, 522, 672, 821, 971, 1120, -74, -223, -373, -522, -672, -821, -971, -1120,
    82, 246, 411, 575, 740, 904, 1069, 1233, -82, -246, -411, -575, -740, -904, -1069, -1233,
    90, 271, 452, 633, 814, 995, 1176, 1357, -90, -271, -452, -633, -814, -995, -1176, -1357,
    99, 298, 497, 696, 895, 1094, 1293, 1492, -99, -298, -497, -696, -895, -1094, -1293, -1492,
    109, 328, 547, 766, 985, 1204, 1423, 1642, -109, -328, -547, -766, -985, -1204, -1423, -1642,
    120, 360, 601, 841, 1083, 1323, 1564, 1804, -120, -360, -601, -841, -1083, -1323, -1564, -1804,
    132, 397, 662, 927, 1192, 1457, 1722, 1987, -132, -397, -662, -927, -1192, -1457, -1722, -1987,
    145, 436, 728, 1019, 1311, 1602, 1894, 2185, -145, -436, -728, -1019, -1311, -1602, -1894, -2185,
    160, 480, 801, 1121, 1442, 1762, 2083, 2403, -160, -480, -801, -1121, -1442, -1762, -2083, -2403,
    176, 528, 881, 1233, 1587, 1939, 2292, 2644, -176, -528, -881, -1233, -1587, -1939, -2292, -2644,
    194, 582, 970, 1358, 1746, 2134, 2522, 2910, -194, -582, -970, -1358, -1746, -2134, -2522, -2910,
    213, 639, 1066, 1492, 1920, 2346, 2773, 3199, -213, -639, -1066, -1492, -1920, -2346, -2773, -3199,
    234, 703, 1173, 1642, 2112, 2581, 3051, 3520, -234, -703, -1173, -1642, -2112, -2581, -3051, -3520,
    258, 774, 1291, 1807, 2324, 2840, 3357, 3873, -258, -774, -1291, -1807, -2324, -2840, -3357, -3873,
    284, 852, 1420, 1988, 2556, 3124, 3692, 4260, -284, -852, -1420, -1988, -2556, -3124, -3692, -4260,
    312, 936, 1561, 2185, 2811, 3435, 4060, 4684, -312, -936, -1561, -2185, -2811, -3435, -4060, -4684,
    343, 1030, 1717, 2404, 3092, 3779, 4466, 5153, -343, -1030, -1717, -2404, -3092, -3779, -4466, -5153,
    378, 1134, 1890, 2646, 3402, 4158, 4914, 5670, -378, -1134, -1890, -2646, -3402, -4158, -4914, -5670,
    415, 1246, 2078, 2909, 3742, 4573, 5405, 6236, -415, -1246, -2078, -2909, -3742, -4573, -5405, -6236,
    457, 1372, 2287, 3202, 4117, 5032, 5947, 6862, -457, -1372, -2287, -3202, -4117, -5032, -5947, -6862,
    503, 1509, 2516, 3522, 4529, 5535, 6542, 7548, -503, -1509, -2516, -3522, -4529, -5535, -6542, -7548,
    553, 1660, 2767, 3874, 4981, 6088, 7195, 8302, -553, -1660, -2767, -3874, -4981, -6088, -7195, -8302,
    608, 1825, 3043, 4260, 5479, 6696, 7914, 9131, -608, -1825, -3043, -4260, -5479, -6696, -7914, -9131,
    669, 2008, 3348, 4687, 6027, 7366, 8706, 10045, -669, -2008, -3348, -4687, -6027, -7366, -8706, -10045,
    736, 2209, 3683, 5156, 6630, 8103, 9577, 11050, -736, -2209, -3683, -5156, -6630, -8103, -9577, -11050,
    810, 2431, 4052, 5673, 7294, 8915, 10536, 12157, -810, -2431, -4052, -5673, -7294, -8915, -10536, -12157,
    891, 2674, 4457, 6240, 8023, 9806, 11589, 13372, -891, -2674, -4457, -6240, -8023, -9806, -11589, -13372,
    980, 2941, 4902, 6863, 8825, 10786, 12747, 14708, -980, -2941, -4902, -6863, -8825, -10786, -12747, -14708,
    1078, 3235, 5393, 7550, 9708, 11865, 14023, 16180, -1078, -3235, -5393, -7550, -9708, -11865, -14023, -16180,
    1186, 3559, 5932, 8305, 10679, 13052, 15425, 17798, -1186, -3559, -5932, -8305, -10679, -13052, -15425, -17798,
    1305, 3915, 6526, 9136, 11747, 14357, 16968, 19578, -1305, -3915, -6526, -9136, -11747, -14357, -16968, -19578,
    1435, 4306, 7178, 10049, 12922, 15793, 18665, 21536, -1435, -4306, -7178, -10049, -12922, -15793, -18665, -21536,
    1579, 4737, 7896, 11054, 14214, 17372, 20531, 23689, -1579, -4737, -7896, -11054, -14214, -17372, -20531, -23689,
    1737, 5211, 8686, 12160, 15636, 19110, 22585, 26059, -1737, -5211, -8686, -12160, -15636, -19110, -22585, -26059,
    1911, 5733, 9555, 13377, 17200, 21022, 24844, 28666, -1911, -5733, -9555, -13377, -17200, -21022, -24844, -28666,
    2102, 6306, 10511, 14715, 18920, 23124, 27329, 31533, -2102, -6306, -10511, -14715, -18920, -23124, -27329, -31533,
    2312, 6937, 11562, 16187, 20812, 25437, 30062, 34687, -2312, -6937, -11562, -16187, -20812, -25437, -30062, -34687,
    2543, 7630, 12718, 17805, 22893, 27980, 33068, 38155, -2543, -7630, -12718, -17805, -22893, -27980, -33068, -38155,
    2798, 8394, 13990, 19586, 25183, 30779, 36375, 41971, -2798, -8394, -13990, -19586, -25183, -30779, -36375, -41971,
    3077, 9232, 15388, 21543, 27700, 33855, 40011, 46166, -3077, -9232, -15388, -21543, -27700, -33855, -40011, -46166,
    3385, 10156, 16928, 23699, 30471, 37242, 44014, 50785, -3385, -10156, -16928, -23699, -30471, -37242, -44014, -50785,
    3724, 11172, 18621, 26069, 33518, 40966, 48415, 55863, -3724, -11172, -18621, -26069, -33518, -40966, -48415, -55863,
    4095, 12286, 20478, 28669, 36862, 45053, 53245, 61436, -4095, -12286, -20478, -28669, -36862, -45053, -53245, -61436
};
static const uint8_t strum_ntab[89 * 16] = {
    0, 0, 0, 0, 2, 4, 6, 8, 0, 0, 0, 0, 2, 4, 6, 8,
    0, 0, 0, 0, 3, 5, 7, 9, 0, 0, 0, 0, 3, 5, 7, 9,
    1, 1, 1, 1, 4, 6, 8, 10, 1, 1, 1, 1, 4, 6, 8, 10,
    2, 2, 2, 2, 5, 7, 9, 11, 2, 2, 2, 2, 5, 7, 9, 11,
    3, 3, 3, 3, 6, 8, 10, 12, 3, 3, 3, 3, 6, 8, 10, 12,
    4, 4, 4, 4, 7, 9, 11, 13, 4, 4, 4, 4, 7, 9, 11, 13,
    5, 5, 5, 5, 8, 10, 12, 14, 5, 5, 5, 5, 8, 10, 12, 14,
    6, 6, 6, 6, 9, 11, 13, 15, 6, 6, 6, 6, 9, 11, 13, 15,
    7, 7, 7, 7, 10, 12, 14, 16, 7, 7, 7, 7, 10, 12, 14, 16,
    8, 8, 8, 8, 11, 13, 15, 17, 8, 8, 8, 8, 11, 13, 15, 17,
    9, 9, 9, 9, 12, 14, 16, 18, 9, 9, 9, 9, 12, 14, 16, 18,
    10, 10, 10, 10, 13, 15, 17, 19, 10, 10, 10, 10, 13, 15, 17, 19,
    11, 11, 11, 11, 14, 16, 18, 20, 11, 11, 11, 11, 14, 16, 18, 20,
    12, 12, 12, 12, 15, 17, 19, 21, 12, 12, 12, 12, 15, 17, 19, 21,
    13, 13, 13, 13, 16, 18, 20, 22, 13, 13, 13, 13, 16, 18, 20, 22,
    14, 14, 14, 14, 17, 19, 21, 23, 14, 14, 14, 14, 17, 19, 21, 23,
    15, 15, 15, 15, 18, 20, 22, 24, 15, 15, 15, 15, 18, 20, 22, 24,
    16, 16, 16, 16, 19, 21, 23, 25, 16, 16, 16, 16, 19, 21, 23, 25,
    17, 17, 17, 17, 20, 22, 24, 26, 17, 17, 17, 17, 20, 22, 24, 26,
    18, 18, 18, 18, 21, 23, 25, 27, 18, 18, 18, 18, 21, 23, 25, 27,
    19, 19, 19, 19, 22, 24, 26, 28, 19, 19, 19, 19, 22, 24, 26, 28,
    20, 20, 20, 20, 23, 25, 27, 29, 20, 20, 20, 20, 23, 25, 27, 29,
    21, 21, 21, 21, 24, 26, 28, 30, 21, 21, 21, 21, 24, 26, 28, 30,
    22, 22, 22, 22, 25, 27, 29, 31, 22, 22, 22, 22, 25, 27, 29, 31,
    23, 23, 23, 23, 26, 28, 30, 32, 23, 23, 23, 23, 26, 28, 30, 32,
    24, 24, 24, 24, 27, 29, 31, 33, 24, 24, 24, 24, 27, 29, 31, 33,
    25, 25, 25, 25, 28, 30, 32, 34, 25, 25, 25, 25, 28, 30, 32, 34,
    26, 26, 26, 26, 29, 31, 33, 35, 26, 26, 26, 26, 29, 31, 33, 35,
    27, 27, 27, 27, 30, 32, 34, 36, 27, 27, 27, 27, 30, 32, 34, 36,
    28, 28, 28, 28, 31, 33, 35, 37, 28, 28, 28, 28, 31, 33, 35, 37,
    29, 29, 29, 29, 32, 34, 36, 38, 29, 29, 29, 29, 32, 34, 36, 38,
    30, 30, 30, 30, 33, 35, 37, 39, 30, 30, 30, 30, 33, 35, 37, 39,
    31, 31, 31, 31, 34, 36, 38, 40, 31, 31, 31, 31, 34, 36, 38, 40,
    32, 32, 32, 32, 35, 37, 39, 41, 32, 32, 32, 32, 35, 37, 39, 41,
    33, 33, 33, 33, 36, 38, 40, 42, 33, 33, 33, 33, 36, 38, 40, 42,
    34, 34, 34, 34, 37, 39, 41, 43, 34, 34, 34, 34, 37, 39, 41, 43,
    35, 35, 35, 35, 38, 40, 42, 44, 35, 35, 35, 35, 38, 40, 42, 44,
    36, 36, 36, 36, 39, 41, 43, 45, 36, 36, 36, 36, 39, 41, 43, 45,
    37, 37, 37, 37, 40, 42, 44, 46, 37, 37, 37, 37, 40, 42, 44, 46,
    38, 38, 38, 38, 41, 43, 45, 47, 38, 38, 38, 38, 41, 43, 45, 47,
    39, 39, 39, 39, 42, 44, 46, 48, 39, 39, 39, 39, 42, 44, 46, 48,
    40, 40, 40, 40, 43, 45, 47, 49, 40, 40, 40, 40, 43, 45, 47, 49,
    41, 41, 41, 41, 44, 46, 48, 50, 41, 41, 41, 41, 44, 46, 48, 50,
    42, 42, 42, 42, 45, 47, 49, 51, 42, 42, 42, 42, 45, 47, 49, 51,
    43, 43, 43, 43, 46, 48, 50, 52, 43, 43, 43, 43, 46, 48, 50, 52,
    44, 44, 44, 44, 47, 49, 51, 53, 44, 44, 44, 44, 47, 49, 51, 53,
    45, 45, 45, 45, 48, 50, 52, 54, 45, 45, 45, 45, 48, 50, 52, 54,
    46, 46, 46, 46, 49, 51, 53, 55, 46, 46, 46, 46, 49, 51, 53, 55,
    47, 47, 47, 47, 50, 52, 54, 56, 47, 47, 47, 47, 50, 52, 54, 56,
    48, 48, 48, 48, 51, 53, 55, 57, 48, 48, 48, 48, 51, 53, 55, 57,
    49, 49, 49, 49, 52, 54, 56, 58, 49, 49, 49, 49, 52, 54, 56, 58,
    50, 50, 50, 50, 53, 55, 57, 59, 50, 50, 50, 50, 53, 55, 57, 59,
    51, 51, 51, 51, 54, 56, 58, 60, 51, 51, 51, 51, 54, 56, 58, 60,
    52, 52, 52, 52, 55, 57, 59, 61, 52, 52, 52, 52, 55, 57, 59, 61,
    53, 53, 53, 53, 56, 58, 60, 62, 53, 53, 53, 53, 56, 58, 60, 62,
    54, 54, 54, 54, 57, 59, 61, 63, 54, 54, 54, 54, 57, 59, 61, 63,
    55, 55, 55, 55, 58, 60, 62, 64, 55, 55, 55, 55, 58, 60, 62, 64,
    56, 56, 56, 56, 59, 61, 63, 65, 56, 56, 56, 56, 59, 61, 63, 65,
    57, 57, 57, 57, 60, 62, 64, 66, 57, 57, 57, 57, 60, 62, 64, 66,
    58, 58, 58, 58, 61, 63, 65, 67, 58, 58, 58, 58, 61, 63, 65, 67,
    59, 59, 59, 59, 62, 64, 66, 68, 59, 59, 59, 59, 62, 64, 66, 68,
    60, 60, 60, 60, 63, 65, 67, 69, 60, 60, 60, 60, 63, 65, 67, 69,
    61, 61, 61, 61, 64, 66, 68, 70, 61, 61, 61, 61, 64, 66, 68, 70,
    62, 62, 62, 62, 65, 67, 69, 71, 62, 62, 62, 62, 65, 67, 69, 71,
    63, 63, 63, 63, 66, 68, 70, 72, 63, 63, 63, 63, 66, 68, 70, 72,
    64, 64, 64, 64, 67, 69, 71, 73, 64, 64, 64, 64, 67, 69, 71, 73,
    65, 65, 65, 65, 68, 70, 72, 74, 65, 65, 65, 65, 68, 70, 72, 74,
    66, 66, 66, 66, 69, 71, 73, 75, 66, 66, 66, 66, 69, 71, 73, 75,
    67, 67, 67, 67, 70, 72, 74, 76, 67, 67, 67, 67, 70, 72, 74, 76,
    68, 68, 68, 68, 71, 73, 75, 77, 68, 68, 68, 68, 71, 73, 75, 77,
    69, 69, 69, 69, 72, 74, 76, 78, 69, 69, 69, 69, 72, 74, 76, 78,
    70, 70, 70, 70, 73, 75, 77, 79, 70, 70, 70, 70, 73, 75, 77, 79,
    71, 71, 71, 71, 74, 76, 78, 80, 71, 71, 71, 71, 74, 76, 78, 80,
    72, 72, 72, 72, 75, 77, 79, 81, 72, 72, 72, 72, 75, 77, 79, 81,
    73, 73, 73, 73, 76, 78, 80, 82, 73, 73, 73, 73, 76, 78, 80, 82,
    74, 74, 74, 74, 77, 79, 81, 83, 74, 74, 74, 74, 77, 79, 81, 83,
    75, 75, 75, 75, 78, 80, 82, 84, 75, 75, 75, 75, 78, 80, 82, 84,
    76, 76, 76, 76, 79, 81, 83, 85, 76, 76, 76, 76, 79, 81, 83, 85,
    77, 77, 77, 77, 80, 82, 84, 86, 77, 77, 77, 77, 80, 82, 84, 86,
    78, 78, 78, 78, 81, 83, 85, 87, 78, 78, 78, 78, 81, 83, 85, 87,
    79, 79, 79, 79, 82, 84, 86, 88, 79, 79, 79, 79, 82, 84, 86, 88,
    80, 80, 80, 80, 83, 85, 87, 88, 80, 80, 80, 80, 83, 85, 87, 88,
    81, 81, 81, 81, 84, 86, 88, 88, 81, 81, 81, 81, 84, 86, 88, 88,
    82, 82, 82, 82, 85, 87, 88, 88, 82, 82, 82, 82, 85, 87, 88, 88,
    83, 83, 83, 83, 86, 88, 88, 88, 83, 83, 83, 83, 86, 88, 88, 88,
    84, 84, 84, 84, 87, 88, 88, 88, 84, 84, 84, 84, 87, 88, 88, 88,
    85, 85, 85, 85, 88, 88, 88, 88, 85, 85, 85, 85, 88, 88, 88, 88,
    86, 86, 86, 86, 88, 88, 88, 88, 86, 86, 86, 86, 88, 88, 88, 88,
    87, 87, 87, 87, 88, 88, 88, 88, 87, 87, 87, 87, 88, 88, 88, 88
};

static inline void strum_tables(void) { }                     /* kept for callers: the tables are constant now */

static inline void strum_adpcm_start(strum_adpcm_t *a, uint32_t off, uint32_t len, int16_t pred, uint8_t idx)
{
    a->src = STRUM_BANK + off;
    a->left = len;
    a->pred = pred;
    a->idx = idx;
    a->hi = 0;
}

/* the next decoded sample (0 once the stream has ended) */
static inline int32_t strum_adpcm_next(strum_adpcm_t *a)
{
    if (!a->left) return 0;
    uint32_t b = *a->src, code;
    if (a->hi) { code = b >> 4; a->src++; } else code = b & 15;
    a->hi ^= 1;
    a->left--;
    uint32_t k = (uint32_t)a->idx * 16 + code;
    int32_t v = a->pred + strum_dtab[k];
    v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
    a->pred = (int16_t)v;
    a->idx = strum_ntab[k];
    return v;
}

/* the bank note for a MIDI note: the nearest root (ties go to the lower one, so the sample is pitched up) */
static inline int strum_note_index(int midi)
{
    int best = 0, bd = 1000;
    for (int i = 0; i < STRUM_NOTES; i++) {
        int d = midi - strum_notes[i].root;
        int a = d < 0 ? -d + 1 : d;              /* -1 counts as 2: prefer pitching a sample up by one */
        if (a < bd) { bd = a; best = i; }
    }
    return best;
}

/* Q16 pitch step for playing `midi` from bank note `i`, times bend (Q16, 65536 = none) */
static inline uint32_t strum_step(int i, int midi, uint32_t bend_q16)
{
    int k = midi - strum_notes[i].root;
    k = k < -24 ? -24 : k > 24 ? 24 : k;
    uint32_t s = (uint32_t)(((uint64_t)strum_semis_q16[k + 24] * bend_q16) >> 16);
    return s > STRUM_MAX_STEP ? STRUM_MAX_STEP : s < 1024 ? 1024 : s;
}

/* Starts `midi` on `string` at gain (Q15). A note still ringing on that string fades out over the next render call. */
static inline void strum_pluck(strum_strings_t *v, int string, int midi, int32_t gain, uint32_t bend_q16)
{
    strum_player_t *free = 0, *quiet = 0;
    for (int i = 0; i < STRUM_PLAYERS; i++) {
        strum_player_t *p = &v->p[i];
        if (p->active && p->string == string) {
            p->string = STRUM_NONE;               /* fade the old note out */
            p->target = 0;
        }
    }
    for (int i = 0; i < STRUM_PLAYERS; i++) {
        strum_player_t *p = &v->p[i];
        if (!p->active) { if (!free) free = p; }
        else if (p->string == STRUM_NONE && (!quiet || p->gain < quiet->gain)) quiet = p;
    }
    strum_player_t *p = free ? free : quiet;      /* every player busy: take the quietest fading note */
    if (!p) return;
    int n = strum_note_index(midi);
    const strum_note_t *s = &strum_notes[n];
    strum_adpcm_start(&p->att, s->attack_off, s->attack_len, s->attack_pred, s->attack_idx);
    strum_adpcm_start(&p->body, s->body_off, s->body_len, s->body_pred, s->body_idx);
    p->ring[1] = (int16_t)strum_adpcm_next(&p->body);   /* body sample 0; sample -1 repeats it */
    p->ring[0] = p->ring[1];
    p->ring[2] = (int16_t)strum_adpcm_next(&p->body);
    p->ring[3] = (int16_t)strum_adpcm_next(&p->body);
    p->tl_prev[0] = p->tl_prev[1] = 0;
    p->tl_next = 0;
    p->pos = 0;
    p->step0 = strum_step(n, midi, 65536);
    p->step = strum_step(n, midi, bend_q16);
    p->end = (STRUM_ATTACK - STRUM_XFADE) + 2 * s->body_len;
    p->gain = 0;                                  /* ramps up over the first call: the attack keeps its shape */
    p->target = gain;
    p->string = (uint8_t)string;
    p->active = 1;
}

/* Sets the target level of the note on `string` (damping: a lower target each call) */
/* bends every sounding note to bend_q16 (Q16, 65536 = none) from its unbent step, so all strings, ringing or new, sit
 * at one pitch bend; the same clamp as strum_step */
static inline void strum_bend_all(strum_strings_t *v, uint32_t bend_q16)
{
    for (int i = 0; i < STRUM_PLAYERS; i++) {
        strum_player_t *p = &v->p[i];
        if (!p->active) continue;
        uint32_t s = (uint32_t)(((uint64_t)p->step0 * bend_q16) >> 16);
        p->step = s > STRUM_MAX_STEP ? STRUM_MAX_STEP : s < 1024 ? 1024 : s;
    }
}

static inline void strum_string_target(strum_strings_t *v, int string, int32_t target)
{
    for (int i = 0; i < STRUM_PLAYERS; i++)
        if (v->p[i].active && v->p[i].string == string) v->p[i].target = target;
}

static inline int32_t strum_string_gain(const strum_strings_t *v, int string)
{
    for (int i = 0; i < STRUM_PLAYERS; i++)
        if (v->p[i].active && v->p[i].string == string) return v->p[i].target;
    return -1;
}

/* The decoder in locals, for the loops below: the state lives in registers, not in the player, while a loop runs */
typedef struct { const uint8_t *src; uint32_t left, idx, hi; int32_t pred; } strum_dec_t;
static inline void strum_dec_load(strum_dec_t *d, const strum_adpcm_t *a)
{ d->src = a->src; d->left = a->left; d->idx = a->idx; d->hi = a->hi; d->pred = a->pred; }
static inline void strum_dec_store(const strum_dec_t *d, strum_adpcm_t *a)
{ a->src = d->src; a->left = d->left; a->idx = (uint8_t)d->idx; a->hi = (uint8_t)d->hi; a->pred = (int16_t)d->pred; }
static inline int32_t strum_dec_next(strum_dec_t *d)
{
    if (!d->left) return 0;
    uint32_t b = *d->src, code = d->hi ? b >> 4 : b & 15;
    d->src += d->hi;
    d->hi ^= 1;
    d->left--;
    uint32_t k = d->idx * 16 + code;
    int32_t v = d->pred + strum_dtab[k];
    v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
    d->pred = v;
    d->idx = strum_ntab[k];
    return v;
}

/* the body's midpoint between ring[1] and ring[2] */
static inline int32_t strum_mid(int32_t r0, int32_t r1, int32_t r2, int32_t r3)
{
    int32_t m = (9 * (r1 + r2) - r0 - r3) >> 4;
    return m < -32768 ? -32768 : m > 32767 ? 32767 : m;
}

/* The Blackfin kernels (strum_dsp.S): bit for bit the C loops they replace below. Host builds and -DSTRUM_C_REF keep the C. */
#if defined(__bfin__) && !defined(STRUM_C_REF)
#define STRUM_ASM 1
#ifndef STRUM_NO_ATTACK
#define STRUM_ASM_ATTACK 1
#endif
#ifndef STRUM_NO_BODY
#define STRUM_ASM_BODY 1
#endif
#ifndef STRUM_NO_MIX
#define STRUM_ASM_MIX 1
#endif
#endif
typedef struct { const uint8_t *src; int32_t pred; uint32_t idx; int32_t r[4]; const int32_t *dtab; const uint8_t *ntab;
                 int16_t *out; int32_t n; } strum_run_t;
typedef struct { const int16_t *buf; uint32_t rel, step; int32_t g, dg; int32_t *acc; int32_t n; } strum_mix_t;
#ifdef STRUM_ASM
_Static_assert(__builtin_offsetof(strum_run_t, r) == 12 && __builtin_offsetof(strum_run_t, dtab) == 28 &&
               __builtin_offsetof(strum_run_t, out) == 36 && __builtin_offsetof(strum_run_t, n) == 40, "strum_run_t (strum_dsp.S)");
_Static_assert(__builtin_offsetof(strum_mix_t, acc) == 20 && __builtin_offsetof(strum_mix_t, n) == 24, "strum_mix_t (strum_dsp.S)");
void strum_attack_run(strum_run_t *a);      /* n whole bytes -> 2n samples */
void strum_body_run(strum_run_t *a);        /* n whole bytes -> 4n timeline samples */
void strum_mix(strum_mix_t *m);             /* n >= 1 output samples */
#endif

/* produces timeline samples tl_next .. last into o (o[0] = sample tl_next). The body part is the 2x upsampled body:
 * even offsets from the attack's end are body samples (ring[1]), odd ones the midpoint of ring[1] and ring[2], after
 * which the ring moves on by one body sample. */
static inline void strum_produce(strum_player_t *p, int16_t *o, int32_t last)
{
    const int32_t a_end = STRUM_ATTACK - STRUM_XFADE;
    int32_t k = p->tl_next;
    strum_dec_t at, bd;
    strum_dec_load(&at, &p->att);
    strum_dec_load(&bd, &p->body);
    int32_t r0 = p->ring[0], r1 = p->ring[1], r2 = p->ring[2], r3 = p->ring[3];
    if (k < a_end) {
        int32_t stop = last + 1 < a_end ? last + 1 : a_end;
#ifdef STRUM_ASM_ATTACK
        if (k < stop && at.hi) *o++ = (int16_t)strum_dec_next(&at), k++;          /* finish the byte in hand */
        int32_t nb = (stop - k) >> 1;
        if (nb > (int32_t)(at.left >> 1)) nb = (int32_t)(at.left >> 1);
        if (nb > 0) {                                                            /* whole bytes in strum_dsp.S */
            strum_run_t a = { at.src, at.pred, at.idx, { 0, 0, 0, 0 }, strum_dtab, strum_ntab, o, nb };
            strum_attack_run(&a);
            at.src = a.src; at.pred = a.pred; at.idx = a.idx; at.left -= (uint32_t)(2 * nb);
            o = a.out; k += 2 * nb;
        }
#endif
        for (; k < stop; k++) *o++ = (int16_t)strum_dec_next(&at);
    }
    if (k < STRUM_ATTACK && k <= last) {
        int32_t stop = last + 1 < STRUM_ATTACK ? last + 1 : STRUM_ATTACK;
        for (; k < stop; k++) {
            int32_t a = strum_dec_next(&at), b;
            if (!((k - a_end) & 1)) b = r1;
            else { b = strum_mid(r0, r1, r2, r3); r0 = r1; r1 = r2; r2 = r3; r3 = strum_dec_next(&bd); }
            *o++ = (int16_t)(a + (((b - a) * (k - a_end)) >> 7));
        }
    }
    if (k <= last) {
        if ((k - a_end) & 1) {
            *o++ = (int16_t)strum_mid(r0, r1, r2, r3);
            r0 = r1; r1 = r2; r2 = r3; r3 = strum_dec_next(&bd);
            k++;
        }
        int32_t pairs = (last + 1 - k) >> 1;
        /* body samples left in the stream: decode them without the per-sample end check (a byte = two samples =
         * four timeline samples at a time once on a byte boundary), then zeros */
        int32_t live = pairs < (int32_t)bd.left ? pairs : (int32_t)bd.left;
        const int32_t *dt = strum_dtab;
        const uint8_t *nt = strum_ntab;
        const uint8_t *src = bd.src;
        uint32_t idx = bd.idx;
        int32_t pred = bd.pred, i = 0;
        if (bd.hi && live > 0) {                                /* finish the byte in hand */
            uint32_t q = idx * 16 + (*src++ >> 4);
            pred += dt[q]; pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred; idx = nt[q];
            o[0] = (int16_t)r1; o[1] = (int16_t)strum_mid(r0, r1, r2, r3); o += 2;
            r0 = r1; r1 = r2; r2 = r3; r3 = pred;
            i = 1;
        }
#ifdef STRUM_ASM_BODY
        if (i + 1 < live) {                                     /* whole bytes in strum_dsp.S */
            int32_t nb = (live - i) >> 1;
            strum_run_t a = { src, pred, idx, { r0, r1, r2, r3 }, dt, nt, o, nb };
            strum_body_run(&a);
            src = a.src; pred = a.pred; idx = a.idx; r0 = a.r[0]; r1 = a.r[1]; r2 = a.r[2]; r3 = a.r[3]; o = a.out;
            i += 2 * nb;
        }
#endif
        for (; i + 1 < live; i += 2) {
            uint32_t byte = *src++;
            uint32_t q = idx * 16 + (byte & 15);
            int32_t v1 = pred + dt[q];
            v1 = v1 < -32768 ? -32768 : v1 > 32767 ? 32767 : v1;
            idx = nt[q];
            q = idx * 16 + (byte >> 4);
            int32_t v2 = v1 + dt[q];
            v2 = v2 < -32768 ? -32768 : v2 > 32767 ? 32767 : v2;
            idx = nt[q];
            pred = v2;
            o[0] = (int16_t)r1; o[1] = (int16_t)strum_mid(r0, r1, r2, r3);
            o[2] = (int16_t)r2; o[3] = (int16_t)strum_mid(r1, r2, r3, v1);
            o += 4;
            r0 = r2; r1 = r3; r2 = v1; r3 = v2;
        }
        uint32_t hi = 0;                                        /* whole bytes so far */
        if (i < live) {                                         /* a low nibble left: the byte stays in hand */
            uint32_t q = idx * 16 + (*src & 15);
            pred += dt[q]; pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred; idx = nt[q];
            o[0] = (int16_t)r1; o[1] = (int16_t)strum_mid(r0, r1, r2, r3); o += 2;
            r0 = r1; r1 = r2; r2 = r3; r3 = pred;
            hi = 1;
            i++;
        }
        if (live > 0) { bd.src = src; bd.idx = idx; bd.pred = pred; bd.hi = hi; }
        bd.left -= (uint32_t)live;
        for (int32_t i = live; i < pairs; i++) {
            o[0] = (int16_t)r1;
            o[1] = (int16_t)strum_mid(r0, r1, r2, r3);
            o += 2;
            r0 = r1; r1 = r2; r2 = r3; r3 = 0;
        }
        k += 2 * pairs;
        if (k <= last) { *o++ = (int16_t)r1; k++; }             /* an even sample left over */
    }
    strum_dec_store(&at, &p->att);
    strum_dec_store(&bd, &p->body);
    p->ring[0] = (int16_t)r0; p->ring[1] = (int16_t)r1; p->ring[2] = (int16_t)r2; p->ring[3] = (int16_t)r3;
    p->tl_next = k;
}

/* Adds n (<= 128) samples of every active player into acc (sample scale 32767 per string at gain 1) */
static inline void strum_render(strum_strings_t *v, int32_t *acc, int n)
{
    int16_t buf[STRUM_BUF];
    for (int k = 0; k < STRUM_PLAYERS; k++) {
        strum_player_t *p = &v->p[k];
        if (!p->active) continue;
        uint32_t pos = p->pos, step = p->step;
        /* outputs before the end of the note: one division per player per call */
        uint32_t room = ((p->end - 1) << 16) - pos;
        int ne = (pos >> 16) + 1 >= p->end ? 0 : (int)(room / step) + 1;
        if (ne > n) ne = n;
        /* buf[0] = timeline sample base = tl_next - 2: with a step below 1 the first read can start there */
        int32_t base = p->tl_next - 2;
        if (ne > 0) {
            int32_t last = (int32_t)((pos + (uint32_t)(ne - 1) * step) >> 16) + 1;
            buf[0] = p->tl_prev[0];
            buf[1] = p->tl_prev[1];
            if (last >= p->tl_next) strum_produce(p, buf + 2, last);
            p->tl_prev[0] = buf[p->tl_next - 2 - base];
            p->tl_prev[1] = buf[p->tl_next - 1 - base];
        }
        int32_t g = p->gain, dg = (p->target - p->gain) / n;
        uint32_t rel = pos - ((uint32_t)base << 16);            /* Q16 position from base: fits (< STRUM_BUF << 16) */
#ifdef STRUM_ASM_MIX
        if (ne > 0) {
            strum_mix_t m = { buf, rel, step, g, dg, acc, ne };
            strum_mix(&m);
        }
#else
        int32_t *out = acc, *stop = acc + ne;
        const int16_t *bb = buf;
        while (out < stop) {
            const int16_t *x = bb + (rel >> 16);
            int32_t a = x[0], d = (x[1] >> 1) - (a >> 1), f = (int32_t)((rel >> 2) & 0x3FFF);    /* f: Q14 */
            int32_t y = a + (((int32_t)(int16_t)d * (int16_t)f) >> 13);                       /* 16 x 16 */
            *out++ += ((int32_t)(int16_t)y * (int16_t)g) >> 15;                               /* 16 x 16 */
            g += dg;
            rel += step;
        }
#endif
        p->pos = pos + (uint32_t)ne * step;
        p->gain = p->target;
        if (ne < n || p->target == 0) p->active = 0;          /* ended, or faded to silence in this call */
    }
}

#endif
