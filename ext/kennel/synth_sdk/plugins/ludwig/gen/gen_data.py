#!/usr/bin/env python3
"""LUDWIG data, stage 2: analysis.npz (analyze.py) + the samples' attacks -> ludwig_data.h (the plugin's const data).

    python3 -I synth_sdk/plugins/ludwig/gen/gen_data.py ANALYSIS.npz SALAMANDER_DIR OUT.h [--json REPORT.json]
        [--wav-ab DIR]   (also write the splice codec A/B: original | decoded attacks, and its error numbers)

What it writes (ludwig_types.h has the layout):
  per MIDI key 0..127: the tuning (log2 offset from equal temperament: a sampled key's own pitch, the mean
    dominant pitch of partials 1-12 over layers 4/10/16; between them f0 and B interpolated in cents / log B as the
    owner's chromatic runs did; outside A0..C8 the edge key's offset), the donor (the nearest sampled key, +-1
    semitone), the splice length;
  per sampled key (30): the partial ratios f_k / f0 (layer 16's measured partials, the stiff-string series where a
    partial was not found), the partial count (slot < TL/2, below 12 kHz), the TONE pivot (the partial at the
    energy centroid, log2);
  per sampled key x kept layer (30 x 6): per-partial magnitudes on the 44 keyframes as 8-bit codes (unit norm a
    keyframe; amplitude = 32767 x 2^(-code/16) with the table scale S_T (4096) folded in; 255 = silent), the level per
    keyframe (log2, Q11) with the zone gain added, the decay slope after the last keyframe (3.05 s), and the splice:
    the left mic's attack (Ls x 1.07 + 4 samples at 44.1 kHz, Ls = 50 / 40 / 30 ms) in BFPD8 (16-sample groups of 18
    bytes: a shift, the first sample, fifteen int8 steps; bfp8()), and each partial's phase at the crossfade's centre
    (model.fit_phases, 8 bits);
  per played key x kept layer: the phase-matched splice's correlation and pull (model.splice_phased: the donor's
    phases rotated as the engine does, its excerpt resampled by r);
  velocity -> kept-layer position (Q8) through the sfz's layer velocity midpoints.
Zone gain (owner 2026-11-14, by ear): each sampled key's level (RMS 0.05-0.40 s of model.wrap_ts, its own key and
layer, held 1.2 s) pulled onto a straight dB line: a local least-squares line over the sampled keys within +-12
semitones (9 keys; 5-8 at the ends; --zone-half), per layer. 12 over 7: the level steps at chromatic A1..C3's zone edges
0.22 dB mean (7: 0.45; chromatic7 run 2: 0.27). chromatic7 fitted one line over A1..C3 at layer 10; the report lists
both for those keys.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import site, sys
sys.path.append(site.getusersitepackages())
sys.dont_write_bytecode = True
import argparse, json, wave
from multiprocessing import Pool
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
import model as M
import analyze as AN
np.seterr(all='ignore')

S_T = 4096                     # table scale: unit-norm magnitudes -> 4096 (TONE's top needs the headroom)
SPLICE_RMAX = 1.07             # read headroom: a zone's top key (+1 semitone) and its tuning
XNAMES = {}


def name(m): return AN.name(m)


class Data:
    def __init__(s, path):
        z = np.load(path)
        s.keys = [int(x) for x in z['keys']]; s.keep = [int(x) for x in z['keep']]
        s.f0, s.B, s.A, s.fk, s.fdom = z['f0'], z['B'], z['A'].astype(np.float64), z['fk'], z['fdom']
        s.vel, s.lovel, s.hivel = z['vel'], z['lovel'], z['hivel']
        s.idx = {m: i for i, m in enumerate(s.keys)}
        s.N = {m: M.n_partials(m, s.f0[i], s.B[i]) for m, i in s.idx.items()}

    def tuning_own(s, m):
        i = s.idx[m]; fp = float(s.fdom[i].mean())
        h = s.fk[i, 2] / s.fdom[i, 2]
        n = np.arange(1, 129); hf = n * np.sqrt(1 + s.B[i] * n * n) / np.sqrt(1 + s.B[i])
        return fp, np.where(np.isfinite(h), h, hf)

    def f_play(s, m):
        """the played pitch (Hz) of MIDI key m: own (sampled) or interpolated (keynet tuning_interp, no neighbours)"""
        if m in s.idx: return s.tuning_own(m)[0]
        tk = s.keys
        c = np.array([1200 * np.log2(s.f0[s.idx[k]] / M.f_et(k)) for k in tk]); lb = np.log(s.B)
        mm = min(max(m, tk[0]), tk[-1])
        cc = np.interp(mm, tk, c); bb = np.exp(np.interp(mm, tk, lb))
        if m < tk[0] or m > tk[-1]:            # outside A0..C8: the edge key's own offset
            e = tk[0] if m < tk[0] else tk[-1]
            return float(M.f_et(m) * s.tuning_own(e)[0] / M.f_et(e))
        return float(M.f_et(m) * 2 ** (cc / 1200) * np.sqrt(1 + bb))

    def near(s, m):
        return min(s.keys, key=lambda k: (abs(k - m), k))

    def tracks(s, m, li): return s.A[s.idx[m], li]


def load_left(sd, m, L, sec=0.5):
    x = AN.read(sd / f'{name(m)}v{L}.wav').astype(float)
    on = AN.onset_of(x); y = x[0, on:on + int(sec * M.FS)]
    return np.pad(y, (0, max(0, int(sec * M.FS) - len(y))))


def bfp8(x):
    """int16 samples -> the splice codec (BFPD8) bytes and the decoded samples. 16-sample groups of 18 bytes: a shift
    (0..15), the group's first sample (int16, little-endian), then fifteen int8 steps: x[k] = x[k-1] + (d[k] << shift),
    the steps quantised against the decoded samples (closed loop), the smallest shift that fits. A step code's error is
    white at 2^shift / sqrt(12) but the steps of a piano attack are small (most of its energy is low), so it sits 20-25
    dB under plain block floating point's (BFP8) above 4 kHz (gen_data.py --json: the band SNRs)."""
    n = (len(x) + 15) // 16 * 16; x = np.pad(np.asarray(x, np.int64), (0, n - len(x)))
    out = bytearray(); dec = np.zeros(n, np.int64)
    for g in range(0, n, 16):
        v = x[g:g + 16]
        for sh in range(16):
            prev = int(v[0]); q = []; rec = [prev]
            for k in range(1, 16):
                d = int(np.floor((v[k] - prev) / 2 ** sh + 0.5))
                if d > 127 or d < -128: break
                q.append(d); prev = prev + d * 2 ** sh; rec.append(prev)
            if len(q) == 15 and all(-32768 <= r_ <= 32767 for r_ in rec): break
        out.append(sh); out += int(v[0]).to_bytes(2, 'little', signed=True); out += bytes(d & 255 for d in q)
        dec[g:g + 16] = rec
    return bytes(out), dec


def set_job(args):
    path, sd, m, li, L = args
    d = Data(path)
    fp, h = d.tuning_own(m); N = d.N[m]
    dbk = d.tracks(m, li)[M.KF][:, :N]
    x = load_left(sd, m, L)
    k, rho, g = M.splice_search(m, fp, h, dbk, x, 1.0)
    y = M.wrap_ts(m, fp, h, dbk, x, 1.0, 1.2, k=(k, rho, g))
    seg = y[int(0.05 * M.FS):int(0.40 * M.FS)]
    return (m, li), dict(k=k, rho=rho, g=g, lev=float(20 * np.log10(np.sqrt((seg ** 2).mean()) + 1e-30)))


def phase_codes(d, sd, m, L):
    """a sampled key x layer's partial phases at its crossfade centre (model.fit_phases), 8 bits (k / 256 of a turn)"""
    fp, h = d.tuning_own(m); N = d.N[m]
    ph, _, _ = M.fit_phases(m, fp, np.round(h[:N] * 65536) / 65536, N, load_left(sd, m, L))
    return np.round(ph / (2 * np.pi) * 256).astype(np.int64) & 255


def played_job(args):
    """the splice constants of a played key m at layer li: the phase-matched synth (the donor's 8-bit phases, rotated
    as the engine does, model.start_phases) against the donor's excerpt at r: correlation and pull"""
    path, sd, m, li, L = args
    d = Data(path)
    sm = d.near(m); fp = d.f_play(m); fd, hd = d.tuning_own(sm); r = fp / fd; N = d.N[sm]
    hd = np.round(hd[:N] * 65536) / 65536
    dbk = d.tracks(sm, li)[M.KF][:, :N]
    x = load_left(sd, sm, L)
    phc = phase_codes(d, sd, sm, L) * (2 * np.pi / 256)
    ph0 = M.start_phases(m, fp, hd, N, phc, M.nx_of(sm, r))
    rho, g = M.splice_phased(m, fp, hd, dbk, x, r, ph0)
    return (m, li), dict(rho=rho, g=g)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('analysis'); ap.add_argument('salamander'); ap.add_argument('out')
    ap.add_argument('--json'); ap.add_argument('--wav-ab')
    ap.add_argument('--zone-half', type=int, default=12, help='the zone gain line: sampled keys within this many semitones')
    a = ap.parse_args()
    sd = Path(a.salamander); d = Data(a.analysis)
    NK, NL = len(d.keys), len(d.keep)
    with Pool(8) as p:
        sp = dict(p.map(set_job, [(a.analysis, sd, m, li, L) for m in d.keys for li, L in enumerate(d.keep)]))
        pk = dict(p.map(played_job, [(a.analysis, sd, m, li, L) for m in range(21, 109) for li, L in enumerate(d.keep)]))
    # zone gain: a local line over +-7 semitones, per layer
    zg = np.zeros((NK, NL)); lv = np.array([[sp[(m, li)]['lev'] for li in range(NL)] for m in d.keys])
    ks = np.array(d.keys, float)
    for i, m in enumerate(d.keys):
        sel = np.abs(ks - m) <= a.zone_half
        for li in range(NL):
            c = np.polyfit(ks[sel], lv[sel, li], 1); zg[i, li] = np.polyval(c, m) - lv[i, li]
    rep = dict(zone_gain_db={name(m): [round(float(v), 2) for v in zg[i]] for i, m in enumerate(d.keys)})
    zs = [i for i, m in enumerate(d.keys) if 33 <= m <= 48]
    c = np.polyfit(ks[zs], lv[zs, 3], 1)
    rep['chromatic7_way_L10'] = {name(d.keys[i]): round(float(np.polyval(c, d.keys[i]) - lv[i, 3]), 2) for i in zs}
    rep['local_L10'] = {name(d.keys[i]): round(float(zg[i, 3]), 2) for i in zs}

    L = ['/* ludwig_data.h: generated by gen/gen_data.py from the Salamander Grand Piano V3 analysis (gen/analyze.py).',
         ' * Do not edit. Salamander Grand Piano V3 by Alexander Holm, CC-BY 3.0: the magnitudes, levels and tunings are',
         ' * derived data; ld_splice holds excerpts of the samples themselves (each kept layer\'s first 32-54 ms, left mic,',
         ' * BFPD8). README.md, PROVENANCE.md. */', '#include "ludwig_types.h"', '']
    nbytes = {}

    def arr(ty, nm, vals, per=24, tag=None, storage='static '):
        vals = [int(v) for v in vals]
        rows = [', '.join(str(v) for v in vals[i:i + per]) for i in range(0, len(vals), per)]
        L.append(f'{storage}const {ty} {nm}[{len(vals)}] __attribute__((aligned(4))) = {{\n  ' + ',\n  '.join(rows) + '\n};')
        sz = {'uint8_t': 1, 'int8_t': 1, 'int16_t': 2, 'uint16_t': 2, 'int32_t': 4, 'uint32_t': 4}[ty] * len(vals)
        if tag: nbytes[tag] = nbytes.get(tag, 0) + sz
    kb = M.FB[M.KF]
    arr('uint16_t', 'ld_kb', kb, tag='grid', storage='')
    arr('uint32_t', 'ld_rcp', [int(round(65536 / (kb[i + 1] - kb[i]))) for i in range(len(kb) - 1)] + [0], tag='grid', storage='')
    # per MIDI key
    tune, donor, lgf_play = [], [], []
    for m in range(128):
        fp = d.f_play(m)
        tune.append(int(round(np.log2(fp / M.f_et(m)) * 65536)))
        dn = d.near(min(max(m, 21), 108)); donor.append(d.keys.index(dn))
    arr('int16_t', 'ld_tune', tune, tag='keys'); arr('uint8_t', 'ld_donor', donor, tag='keys')
    # velocity -> kept-layer position, Q8 (0 .. 5 x 256)
    mid = (d.lovel + d.hivel) / 2.0
    pos = np.interp(np.arange(128), mid, np.arange(16)) / 3.0
    arr('uint16_t', 'ld_velp', np.round(pos * 256), tag='keys')
    rep['velp_at'] = {v: round(float(pos[v]), 3) for v in (1, 40, 64, 80, 100, 127)}
    # splice pool
    pool = bytearray(); errs = []; ab = []
    sets_src = []
    for i, m in enumerate(d.keys):
        fp, h = d.tuning_own(m); N = d.N[m]
        lgf = int(round(np.log2(fp / 88200 * 2 ** 32) * 65536))
        hq = np.round(h[:N] * 65536).astype(np.int64)
        arr('int32_t', f'ld_h{m}', hq, tag='ratios')
        # TONE pivot: the energy centroid partial (layer 10, frames 0.05-0.5 s), log2 Q8
        D = d.tracks(m, 3)[:, :N]; T = M.FB * M.BS
        e = (10 ** (D[(T > 0.05) & (T < 0.5)] / 10)).mean(0)
        piv = float((e * np.log2(np.arange(1, N + 1))).sum() / e.sum())
        var = float((e * (np.log2(np.arange(1, N + 1)) - piv) ** 2).sum() / e.sum())   # octaves^2
        # TONE: tilt (Q8 codes / octave; a code = 20 log10(2) / 16 dB) -> level change (ln 10 / 20) T^2 var dB -> log2 Q11;
        # ld_tone_comp = ((tilt^2 >> 8) x tq) >> 16
        cdb = 20 * np.log10(2) / 16
        tq = int(round(np.log(10) / 20 * var * (cdb / 256) ** 2 / (20 * np.log10(2)) * 2048 * 2 ** 24))
        rows = []
        for li, Ly in enumerate(d.keep):
            Dk = d.tracks(m, li)[:, :N]
            lev = 10 * np.log10((10 ** (Dk / 10)).sum(1) + 1e-30)
            valid = np.nonzero(lev > -150)[0]; last = int(valid.max())
            Tf = M.FB * M.BS
            fsel = (Tf >= max(2.0, Tf[last] - 1.0)) & (np.arange(320) <= last)
            sl = np.polyfit(Tf[fsel], lev[fsel], 1)[0] if fsel.sum() >= 3 else -6.0
            sl = min(sl, -1.0)                                        # dB/s, never rising
            if last < 319:                                            # recording ended: continue its decay
                for f in range(last + 1, 320):
                    lev[f] = lev[last] + sl * (Tf[f] - Tf[last]); Dk[f] = Dk[last] + (lev[f] - lev[last])
            lk = lev[M.KF]; Dkk = Dk[M.KF]
            code = np.clip(np.round(-16 * ((Dkk - lk[:, None]) / 20 * np.log2(10) + np.log2(S_T / 32767))), 0, 255).astype(int)
            code[Dkk < -150] = 255
            levq = np.clip(np.round((lk + zg[i, li]) / 20 * np.log2(10) * 2048), -32768, 32767)
            rep.setdefault('lev_min_q11', []).append(int(levq.min()))
            slq = int(round(sl * M.BS * 64 / 20 * np.log2(10) * 2048))   # log2 Q11 per 64 blocks
            arr('uint8_t', f'ld_c{m}_{Ly}', code.ravel(), per=32, tag='codes')
            arr('int16_t', f'ld_l{m}_{Ly}', levq, tag='levels')
            # splice
            x = load_left(sd, m, Ly)
            ns = int(np.ceil(M.splice_len(m) * M.FS * SPLICE_RMAX)) + 4
            xi = np.clip(np.round(x[:ns] * 32768), -32768, 32767).astype(np.int32)
            by, dec = bfp8(xi)
            soff = len(pool); pool += by
            e_ = xi - dec[:ns]
            errs.append(dict(key=name(m), layer=Ly, snr_db=float(10 * np.log10((xi.astype(float) ** 2).sum() / max(1.0, (e_.astype(float) ** 2).sum())))))
            if a.wav_ab and Ly in (4, 10, 16): ab.append((m, Ly, xi, dec[:ns]))
            sg = int(round((zg[i, li] / 20 * np.log2(10)) * 2048))
            arr('uint8_t', f'ld_p{m}_{Ly}', phase_codes(d, sd, m, Ly), per=32, tag='phases')
            rows.append(f'{{ ld_c{m}_{Ly}, ld_l{m}_{Ly}, {slq}, {sg}, {ns}, 0, {soff}, ld_p{m}_{Ly} }}')
            sets_src.append(dict(key=name(m), layer=Ly, slope_db_s=round(float(sl), 2), last_frame=last))
        xc = 2 * int(M.splice_len(m) * M.FS) - int(M.XC * M.FS)              # the crossfade's centre, 88.2 kHz samples
        L.append(f'static const ld_skey_t ld_k{m} = {{ {N}, {TL_code(m)}, {int(round(piv * 256))}, {lgf}, {tq}, {xc}, ld_h{m}, {{\n    ' + ',\n    '.join(rows) + ' } };')
        nbytes['keys'] = nbytes.get('keys', 0) + 20 + 6 * 24
    # the splice constants per played key and layer (outside A0..C8: the edge key's)
    R_, G_ = [], []
    for m in range(128):
        mm = min(max(m, 21), 108)
        for li in range(NL):
            S = pk[(mm, li)]; R_.append(int(round(min(max(S['rho'], 0), 1) * 32767))); G_.append(int(round(np.log2(S['g']) * 2048)))
    arr('int16_t', 'ld_pk_rho', R_, tag='keys'); arr('int16_t', 'ld_pk_pull', G_, tag='keys')
    rr = np.array([pk[(m, li)]['rho'] for m in range(21, 109) for li in range(NL)])
    rep['pk_rho'] = dict(mean=float(rr.mean()), median=float(np.median(rr)), below_0p7=int((rr < 0.7).sum()), below_0p5=int((rr < 0.5).sum()), min=float(rr.min()))
    L.append('static const ld_skey_t *const ld_skeys[LD_NSK] = { ' + ', '.join(f'&ld_k{m}' for m in d.keys) + ' };')
    arr('uint8_t', 'ld_splice', pool, per=40, tag='splice')
    L.append(f'#define LD_SPLICE_BYTES {len(pool)}u')
    L.append(f'#define LD_LG_ST {int(round(np.log2(S_T) * 2048))}   /* log2 of the table scale S_T, Q11 */')
    Path(a.out).write_text('\n'.join(L) + '\n')
    nbytes['total'] = sum(v for k, v in nbytes.items())
    snr = np.array([e['snr_db'] for e in errs])
    rep.update(bytes=nbytes, splice_snr_db=dict(min=float(snr.min()), median=float(np.median(snr)), max=float(snr.max()),
                                                worst=sorted(errs, key=lambda e: e['snr_db'])[:6]), sets=sets_src)
    print(json.dumps(dict(bytes=nbytes, pk_rho=rep['pk_rho'], splice_snr=rep['splice_snr_db'], chromatic7_way_L10=rep['chromatic7_way_L10'],
                          local_L10=rep['local_L10'], velp=rep['velp_at']), indent=1))
    if a.json: json.dump(rep, open(a.json, 'w'), indent=1)
    if a.wav_ab:
        out = Path(a.wav_ab); out.mkdir(parents=True, exist_ok=True)
        seq = []
        for m, Ly, xi, dec in ab:
            gap = np.zeros(int(0.25 * M.FS), np.int32)
            seq += [xi, gap, dec, gap, gap]
        y = np.concatenate(seq).astype('<i2')
        with wave.open(str(out / 'splice-codec-ab.wav'), 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(M.FS); w.writeframes(y.tobytes())
        (out / 'splice-codec-ab.txt').write_text('splice-codec-ab.wav: per key and layer (4, 10, 16 of every sampled key, A0 up): the original '
                                                 'attack excerpt, 0.25 s, the BFPD8 decoded one, 0.5 s\n' +
                                                 '\n'.join(f'{name(m)} v{Ly}' for m, Ly, _, _ in ab) + '\n')


def TL_code(m): return 8 if M.TL_of(m) == 256 else 7


if __name__ == '__main__':
    main()
