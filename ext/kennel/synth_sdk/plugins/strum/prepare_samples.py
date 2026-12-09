#!/usr/bin/env python3
"""Strum's sample bank from Jeff Learman's Martin HD28 (Discord SFZ GM Bank, CC0): download, retune, trim, level and
encode to 4-bit IMA ADPCM, then write strum_samples.bin + strum_samples.h next to this file.

    python3 synth_sdk/plugins/strum/prepare_samples.py [--check] [--report DIR]

--check  rebuild and compare with the committed files (exit 1 on a difference).
--report write decoded 44.1 kHz renders of every note (as the plugin's player will hear them, before repitching) and
         a size/error table into DIR.

Each note is two ADPCM streams: the attack (the first ATTACK samples + XFADE, 44.1 kHz) and the body (22.05 kHz from
the attack's end - XFADE onward). The player reads the attack, crossfades into the body over XFADE output samples, and
reads the body at half rate. The raw WAVs are cached in synth_sdk/build/strum/raw (git-ignored), checked by sha256.
Needs numpy and scipy (host only).

Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
Samples: Jeff Learman, Martin HD28 Vintage, Discord SFZ GM Bank instrument 026, CC0 1.0 (see PROVENANCE.md).
"""
import argparse
import hashlib
import zlib
import struct
import sys
import urllib.request
import warnings
from pathlib import Path

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample, resample_poly

HERE = Path(__file__).resolve().parent
RAW = HERE.parents[1] / 'build' / 'strum' / 'raw'
URL = ('https://raw.githubusercontent.com/kinwie/Discord-SFZ-GM-Bank/05d5ed8befa042fd9d99a6d159dfc3673d3f8edc/'
       'Discord%20GM/Melodic/026-Acoustic%20Guitar%20(steel)/')
# root MIDI note, file, sha256
NOTES = [
    (40, 'MartinGM2_040__E2_1.wav', '3d80eb25aa8cbe8d1d2b5971d42a63df279c5429437df6267422ceef1c75b50f'),
    (43, 'MartinGM2_043__G2_1.wav', '574f9b934a6965cfbb9eee1db6918a7bc47ea8577c321ac98ff20872e8da42ed'),
    (46, 'MartinGM2_046_Bb2_1.wav', 'aadf19ca38c73473373a22947f49317dbee0c2b58e040e0115801fe57b76d3e6'),
    (49, 'MartinGM2_049_Db3_1.wav', 'bf57a94a18e63c6c7f90c84c6bf08e998a1ea7e0b8bf1a6a09d31bed77e4a2c7'),
    (52, 'MartinGM2_052__E3_1.wav', 'e2ee2b611260e25bd6dacf00dbe5b3b8c7e5f69cc2cc252461af98025dd284fe'),
    (55, 'MartinGM2_055__G3_1.wav', '694679709136628e7b807a8059a10e4264af8123bf5fc819e9761c4e0e563f29'),
    (58, 'MartinGM2_058_Bb3_1.wav', 'cdacb0918cbe4c2e8da3324f559d94b2be11c3614be6c5da0b7654373e842080'),
    (61, 'MartinGM2_061_Db4_1.wav', '81c1ea3bdd795d7e91b369f47001757ab3e6f82da0aeb4486da9032451cae958'),
    (64, 'MartinGM2_064__E4_1.wav', '1ce5ce765892d3f557cd3c47c7fbba9ac866765d10fe342cb03e00b8be0ee412'),
    (68, 'MartinGM2_068_Ab4_1.wav', '85595b30c7d2fcca30186a3539ca401c4e551e4ca6506c72c26c291a8d333701'),
    (71, 'MartinGM2_071__B4_1.wav', '5278514d5a99ba1871c2a5035335219740d759cc6553a06eb54d82742ae052f3'),
    (74, 'MartinGM2_074__D5_1.wav', '272f34deb22bc1ddc17f01c65b34016a6bc519bacf912aa57aecad827ff2f0da'),
    (77, 'MartinGM2_077__F5_1.wav', '981d8956ffde9ec5b045a3ddf563d3802957e6845079540cf4958797060c415a'),
    (80, 'MartinGM2_080_Ab5_1.wav', '1dfca9cf6adb0f6e4a37ac7ab3818c62c5bab560e6db13373255db7cef23de2e'),
    (83, 'MartinGM2_083__B5_1.wav', 'da4133e56cc7e73f7284f91fd098a0120190deac4c9dbdd59c47f4a08c4a70c5'),
]
SR = 44100
ATTACK = 2048          # attack samples at 44.1 kHz (46 ms), even
XFADE = 128            # attack -> body crossfade, output samples, even
MAX_LEN = 1.48         # seconds kept per note (the player's Q16 position: under 65536 samples)
FADE = 0.25            # seconds of cosine fade at the end
LEVEL_TILT = 0.5       # 0: keep the recorded levels, 1: equal attack loudness for every note
PEAK = 0.89            # largest sample after levelling (-1 dBFS)
MAGIC = b'STRM'
VERSION = 1

# ---- IMA ADPCM (the decoder in strum_samples.h must match decode() bit for bit) ----
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
         107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
         876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
         5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
         27086, 29794, 32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8]


def step_one(pred, idx, code):
    s = STEPS[idx]
    d = s >> 3
    if code & 4: d += s
    if code & 2: d += s >> 1
    if code & 1: d += s >> 2
    pred = pred - d if code & 8 else pred + d
    pred = -32768 if pred < -32768 else 32767 if pred > 32767 else pred
    idx = min(88, max(0, idx + INDEX[code & 7]))
    return pred, idx


STEPS_A = np.array(STEPS)
INDEX_A = np.array(INDEX * 2)
C1, C2 = np.repeat(np.arange(16), 16), np.tile(np.arange(16), 16)


def step_vec(pred, idx, code):
    """step_one over arrays of candidates"""
    s = STEPS_A[idx]
    d = (s >> 3) + np.where(code & 4, s, 0) + np.where(code & 2, s >> 1, 0) + np.where(code & 1, s >> 2, 0)
    return np.clip(np.where(code & 8, pred - d, pred + d), -32768, 32767), np.clip(idx + INDEX_A[code], 0, 88)


def encode(x):
    """int16 array -> (codes as bytes, two per byte, low nibble first; start predictor; start index). Each nibble is
    chosen by a two-sample lookahead: the code whose best follow-up leaves the least squared error over both samples
    (about 1-2 dB better than choosing per sample)."""
    pred, idx = int(x[0]), 0
    while idx < 88 and STEPS[idx] * 4 < abs(int(x[1]) - int(x[0])):     # start the step near the first difference
        idx += 1
    start = (pred, idx)
    x = x.astype(np.int64)
    codes = []
    for i in range(len(x)):
        p1, i1 = step_vec(np.full(256, pred), np.full(256, idx), C1)
        err = (p1 - x[i]) ** 2
        if i + 1 < len(x):
            p2, _ = step_vec(p1, i1, C2)
            err = err + (p2 - x[i + 1]) ** 2
        code = int(C1[int(np.argmin(err))])
        pred, idx = step_one(pred, idx, code)
        codes.append(code)
    if len(codes) & 1:
        codes.append(0)
    packed = bytes(codes[i] | (codes[i + 1] << 4) for i in range(0, len(codes), 2))
    return packed, start


def decode(packed, start, n):
    pred, idx = start
    out = np.empty(n, dtype=np.int32)
    for i in range(n):
        code = (packed[i >> 1] >> (4 * (i & 1))) & 15
        pred, idx = step_one(pred, idx, code)
        out[i] = pred
    return out


# ---- preparation ----
def fetch(name, sha):
    p = RAW / name
    if not p.exists():
        RAW.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(URL + name, timeout=60) as r:
            p.write_bytes(r.read())
    got = hashlib.sha256(p.read_bytes()).hexdigest()
    if got != sha:
        sys.exit(f'{name}: sha256 {got}, expected {sha}')
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        sr, x = wavfile.read(p)
    assert sr == SR and x.dtype == np.int16 and x.ndim == 1, name
    return x.astype(np.float64) / 32768


def cents_off(x, midi):
    """Tuning of a recorded note in cents: the median of partials 2..5, each measured with a parabolic peak fit (the
    fundamental and high partials pull away by string stiffness and body coupling)."""
    g = 440 * 2 ** ((midi - 69) / 12)
    seg = x[int(0.1 * SR):int(0.1 * SR) + 32768]
    seg = seg * np.hanning(len(seg))
    N = 1 << 20
    S = np.abs(np.fft.rfft(seg, N))
    out = []
    for n in range(2, 6):
        lo, hi = int(n * g * 0.97 * N / SR), int(n * g * 1.03 * N / SR)
        k = lo + int(np.argmax(S[lo:hi]))
        a, b, c = np.log(S[k - 1:k + 2])
        f = (k + 0.5 * (a - c) / (a - 2 * b + c)) * SR / N
        out.append(1200 * np.log2(f / (n * g)))
    return float(np.median(out))


def prepare_note(x, midi):
    c = cents_off(x, midi)
    x = resample(x, int(round(len(x) * 2 ** (c / 1200))))          # c < 0 (flat): shorter = higher
    n = min(len(x), int(MAX_LEN * SR)) & ~1
    x = x[:n].copy()
    f = min(int(FADE * SR), n // 2)
    x[n - f:] *= 0.5 + 0.5 * np.cos(np.linspace(0, np.pi, f))
    loud = np.sqrt(np.mean(x[:int(0.2 * SR)] ** 2))
    return x, c, loud


def build():
    notes = []
    for midi, name, sha in NOTES:
        x, c, loud = prepare_note(fetch(name, sha), midi)
        notes.append(dict(midi=midi, x=x, cents=c, loud=loud))
    ref = np.exp(np.mean([np.log(n['loud']) for n in notes]))
    for n in notes:
        n['x'] = n['x'] * (ref / n['loud']) ** LEVEL_TILT
    scale = PEAK / max(np.abs(n['x']).max() for n in notes)
    blob, index = bytearray(), []
    for n in notes:
        x = n['x'] * scale
        att = np.clip(np.round(x[:ATTACK + XFADE] * 32767), -32768, 32767).astype(np.int16)
        lo = resample_poly(x, 1, 2)                                   # 22.05 kHz, sample j = time 2j
        b0 = (ATTACK - XFADE) // 2                                     # body starts XFADE before the attack ends
        body = np.clip(np.round(lo[b0:] * 32767), -32768, 32767).astype(np.int16)
        pa, sa = encode(att)
        pb, sb = encode(body)
        assert (ATTACK - XFADE) + 2 * len(body) < 65536, 'timeline too long for a Q16 position'
        n.update(att=att, body=body, pa=pa, pb=pb, sa=sa, sb=sb, b0=b0)
        crc = lambda pk, st, k: zlib.crc32(decode(pk, st, k).astype('<i2').tobytes())
        index.append((n['midi'], len(blob), len(att), sa, len(blob) + len(pa), len(body), sb,
                      crc(pa, sa, len(att)), crc(pb, sb, len(body))))
        blob += pa + pb
        while len(blob) & 3:
            blob.append(0)
    return notes, bytes(blob), index, scale


def header_text(index, blob):
    rows = ',\n'.join(f'    {{ {m:2d}, {oa:6d}, {na:4d}, {sa[0]:6d}, {sa[1]:2d}, {ob:6d}, {nb:5d}, {sb[0]:6d}, {sb[1]:2d} }}'
                      for m, oa, na, sa, ob, nb, sb, _, _ in index)
    crcs = ',\n'.join(f'    {{ 0x{ca:08x}u, 0x{cb:08x}u }}' for *_, ca, cb in index)
    return f'''/* Generated by prepare_samples.py: do not edit. Strum's sample bank, Jeff Learman's Martin HD28 (CC0).
 * strum_samples.bin: {len(blob)} bytes, sha256 {hashlib.sha256(blob).hexdigest()}
 * Each note: an attack stream at 44.1 kHz ({ATTACK} + {XFADE} samples) and a body stream at 22.05 kHz whose sample j
 * sits at output time {ATTACK - XFADE} + 2j; the player crossfades attack -> body over output samples
 * {ATTACK - XFADE}..{ATTACK - 1}. Streams are 4-bit IMA ADPCM, low nibble first. */
#ifndef STRUM_SAMPLES_H
#define STRUM_SAMPLES_H
#include <stdint.h>
#define STRUM_NOTES   {len(index)}
#define STRUM_ATTACK  {ATTACK}
#define STRUM_XFADE   {XFADE}
typedef struct {{
    uint8_t  root;                  /* MIDI note */
    uint32_t attack_off;            /* byte offsets into the bank */
    uint16_t attack_len;            /* samples */
    int16_t  attack_pred;           /* decoder start state */
    uint8_t  attack_idx;
    uint32_t body_off;
    uint32_t body_len;              /* samples at 22.05 kHz */
    int16_t  body_pred;
    uint8_t  body_idx;
}} strum_note_t;
static const strum_note_t strum_notes[STRUM_NOTES] = {{
{rows}
}};
/* CRC-32 of each stream's decoded samples (int16, little-endian), for the decoder test */
static const uint32_t strum_note_crc[STRUM_NOTES][2] = {{
{crcs}
}};
#endif
'''


def report(notes, blob, scale, out):
    out.mkdir(parents=True, exist_ok=True)
    print(f'bank {len(blob):,} bytes ({len(blob) / 1024:.0f} KiB), scale {scale:.3f}')
    print(' note  tune(c)  len(s)  attack SNR  body SNR  full SNR vs 44.1k  >11kHz lost(dB)')
    for n in notes:
        da = decode(n['pa'], n['sa'], len(n['att'])).astype(float)
        db_ = decode(n['pb'], n['sb'], len(n['body'])).astype(float)
        ref = np.clip(np.round(n['x'] * scale * 32767), -32768, 32767)
        L = len(ref)
        # reconstruct as the player will: attack, crossfade, body by 4-point Hermite interpolation at half rate
        up = np.empty(2 * len(db_))
        p = np.pad(db_, (1, 2), mode='edge')
        up[0::2] = db_
        up[1::2] = (-p[:-3] + 9 * p[1:-2] + 9 * p[2:-1] - p[3:]) / 16
        body_at = np.zeros(L)
        k = min(L - (ATTACK - XFADE), len(up))
        body_at[ATTACK - XFADE:ATTACK - XFADE + k] = up[:k]
        y = body_at.copy()
        y[:ATTACK - XFADE] = da[:ATTACK - XFADE]
        w = np.linspace(0, 1, XFADE, endpoint=False)
        y[ATTACK - XFADE:ATTACK] = da[ATTACK - XFADE:ATTACK] * (1 - w) + body_at[ATTACK - XFADE:ATTACK] * w
        snr = lambda a, b: 10 * np.log10(np.sum(a * a) / max(np.sum((a - b) ** 2), 1e-9))
        att_ref = n['att'].astype(float)
        body_ref = n['body'].astype(float)
        hp = lambda v: np.sum(np.abs(np.fft.rfft(v))[int(11000 * len(v) / SR):] ** 2)
        lost = 10 * np.log10(max(hp(y), 1e-9) / max(hp(ref), 1e-9))
        print(f' {n["midi"]:4d}  {n["cents"]:+6.1f}  {L / SR:6.2f}  {snr(att_ref, da):9.1f}  {snr(body_ref, db_):8.1f}  '
              f'{snr(ref, y):16.1f}  {lost:14.1f}')
        wavfile.write(out / f'note_{n["midi"]:03d}.wav', SR, np.clip(y, -32768, 32767).astype(np.int16))
        wavfile.write(out / f'ref_{n["midi"]:03d}.wav', SR, ref.astype(np.int16))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--report', type=Path)
    a = ap.parse_args()
    notes, blob, index, scale = build()
    text = header_text(index, blob)
    bin_p, h_p = HERE / 'strum_samples.bin', HERE / 'strum_samples.h'
    if a.check:
        ok = bin_p.exists() and bin_p.read_bytes() == blob and h_p.read_text() == text
        print('strum samples: ' + ('match' if ok else 'DIFFER'))
        return 0 if ok else 1
    bin_p.write_bytes(blob)
    h_p.write_text(text)
    print(f'wrote {bin_p.name} ({len(blob):,} bytes) and {h_p.name}')
    if a.report:
        report(notes, blob, scale, a.report)
    return 0


if __name__ == '__main__':
    sys.exit(main())
