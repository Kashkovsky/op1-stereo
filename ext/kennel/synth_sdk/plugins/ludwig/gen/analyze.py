#!/usr/bin/env python3
"""LUDWIG data, stage 1: the Salamander Grand Piano V3 analysis (left mic) -> one npz.

    python3 -I synth_sdk/plugins/ludwig/gen/analyze.py SALAMANDER_DIR OUT.npz

SALAMANDER_DIR is the folder with the 44.1 kHz 16-bit set's WAVs (A0v1.wav .. C8v16.wav) and, one level up,
SalamanderGrandPianoV3.sfz. Salamander Grand Piano V3 by Alexander Holm, CC-BY 3.0 (README.md, PROVENANCE.md).
The WAVs are read with the stdlib wave module; only numpy is imported (run it with python3 -I: the samples are
downloaded data).

Per sampled key (30, A0..C8 every 3 semitones): f0 and the stiffness B fitted on layer 12 (both channels), the measured
partial frequencies (one long FFT of both channels, up to 12 kHz) of layers 4, 10 and 16 and their dominant pitch of
partials 1-12 (fdom; the key's tuning is their mean). Per kept layer (1, 4, 7, 10, 13, 16): the left channel's
partial tracks at the engine's 320 analysis frames (block ages 0..63, then every 8 blocks to 3.05 s), sinusoid
amplitude in dB, partials k = 1..128 of the stiff-string series.

This is the analysis the owner listened to (OP1-Emulator run/drift-piano-2026-11-14: scripts/analyze_piano.py,
bass/common.py, keynet/extract.py), copied here so the plugin's data can be rebuilt from the samples alone: the same
numbers, the per-partial peak search vectorised (np.maximum.reduceat over the same windows) and only the layers the
plugin keeps.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import site, sys
sys.path.append(site.getusersitepackages())
sys.dont_write_bytecode = True
import re, wave
from multiprocessing import Pool
from pathlib import Path
import numpy as np
np.seterr(all='ignore')

FS = 44100
KM = 128                       # partials kept
NT = 320                       # analysis frames
BLK_S = 128 / 88200.0
KEYS = list(range(21, 109, 3))
KEEP = [1, 4, 7, 10, 13, 16]   # the velocity layers the plugin keeps
FLAY = (4, 10, 16)             # layers of the partial frequencies and the tuning
NOTE = {'C': 0, 'C#': 1, 'D': 2, 'D#': 3, 'E': 4, 'F': 5, 'F#': 6, 'G': 7, 'G#': 8, 'A': 9, 'A#': 10, 'B': 11}
INV = {v: k for k, v in NOTE.items()}


def name(m): return f'{INV[m % 12]}{m // 12 - 1}'
def f_et(m): return 440.0 * 2 ** ((np.asarray(m, float) - 69) / 12)
def cents(a, b): return 1200 * np.log2(np.asarray(a, float) / np.asarray(b, float))


def frame_times():
    a = np.array([j if j < 64 else 64 + (j - 64) * 8 for j in range(NT)], float)
    span = np.array([1 if j < 64 else 8 for j in range(NT)], float)
    return (a + span / 2) * BLK_S


def read(path):
    with wave.open(str(path)) as w:
        assert w.getsampwidth() == 2 and w.getframerate() == FS
        n, ch = w.getnframes(), w.getnchannels()
        x = np.frombuffer(w.readframes(n), '<i2').astype(np.float32) / 32768
    return x.reshape(-1, ch).T


def onset_of(x):
    env = np.abs(x).max(0)
    i = int(np.argmax(env > 0.02 * env.max()))
    return max(0, i - int(0.002 * FS))


def parse_sfz(path):
    regs = []
    for line in Path(path).read_text(errors='replace').splitlines():
        if line.startswith('//Release string resonances'): break
        m = re.search(r'sample=44\.1khz16bit\\(\S+)v(\d+)\.wav lokey=(\d+) hikey=(\d+) lovel=(\d+)(?: hivel=(\d+))?', line)
        if m:
            regs.append(dict(note=m[1], layer=int(m[2]), lovel=int(m[5]), hivel=int(m[6] or 127)))
    return regs


def B_EXT(m):
    return 2.98e-3 * 10 ** ((np.log10(2.98e-3) - np.log10(1.27e-4)) / 36 * (m - 87))


def fit_fB(x, f0n):
    """f0 and B from a long steady segment: iterative peak picking with refits of (f_k/k)^2 = f0^2 + f0^2 B k^2"""
    dur = 1.2 if f0n < 300 else 0.6
    s0 = int((0.15 if f0n < 1000 else 0.05) * FS)
    seg = x[:, s0:s0 + int(dur * FS)]
    nf = 1 << 20
    X = np.mean([np.abs(np.fft.rfft(c * np.hanning(len(c)), nf)) for c in seg], 0); hz = FS / nf
    f0, B = f0n, 0.0
    ks, fs = [], []
    kmax = int(min(60, 18000 / f0n))
    top = X.max()
    for k in range(1, kmax + 1):
        fp = k * f0 * np.sqrt(1 + B * k * k)
        if fp > 20000: break
        w = min(0.2 * f0n, 0.03 * fp)
        lo, hi = int((fp - w) / hz), int((fp + w) / hz) + 1
        i = lo + int(np.argmax(X[lo:hi]))
        if X[i] < top * 1e-4: continue
        a, b, c = np.log(X[i - 1] + 1e-12), np.log(X[i] + 1e-12), np.log(X[i + 1] + 1e-12)
        d = 0.5 * (a - c) / (a - 2 * b + c) if (a - 2 * b + c) != 0 else 0.0
        ks.append(k); fs.append((i + d) * hz)
        if len(ks) >= 4:
            kk = np.array(ks, float); yy = (np.array(fs) / kk) ** 2
            A = np.c_[np.ones_like(kk), kk ** 2]
            (c0, c1), *_ = np.linalg.lstsq(A, yy, rcond=None)
            if c0 > 0:
                f0 = float(np.sqrt(c0)); B = float(max(c1 / c0, 0.0))
    if f0n > 1000:
        lo, hi = int(f0n * 2 ** (-60 / 1200) / hz), int(f0n * 2 ** (60 / 1200) / hz) + 1
        i = lo + int(np.argmax(X[lo:hi]))
        a, b, c = np.log(X[i - 1] + 1e-12), np.log(X[i] + 1e-12), np.log(X[i + 1] + 1e-12)
        f0 = float((i + 0.5 * (a - c) / (a - 2 * b + c)) * hz)
        B = float(B_EXT(12 * np.log2(f0n / 440) + 69))
    return f0, B


def track(x, f0, B):
    """partial magnitudes at the 320 frames (FFT peak within +-0.25 f0 of each stiff-string partial), [NT, 256]"""
    T = frame_times()
    L = int(np.clip(4 / f0, 0.025, 0.15) * FS); L += L % 2
    nfft = 1 << int(np.ceil(np.log2(L * 4)))
    win = np.hanning(L).astype(np.float32)
    hz = FS / nfft
    f = np.arange(nfft // 2 + 1) * hz
    k = np.arange(1, 257)
    fk = k * f0 * np.sqrt(1 + B * k * k)
    valid = np.nonzero(fk < 20000)[0]
    half = 0.25 * f0
    lo = np.maximum(np.floor((fk - np.maximum(half, 2 * hz)) / hz).astype(int), 0)
    hi = np.minimum(np.ceil((fk + np.maximum(half, 2 * hz)) / hz).astype(int) + 1, len(f) - 1)
    idx = np.stack([lo[valid], hi[valid]], 1).ravel()
    assert np.all(np.diff(idx) > 0), 'partial windows overlap'
    A = np.zeros((NT, 256), np.float32)
    n = x.shape[1]
    for t_i, t in enumerate(T):
        c = int(t * FS); s = max(0, c - L // 2)
        if s + L > n: break
        seg = x[:, s:s + L]
        S = np.mean([np.abs(np.fft.rfft(ch * win, nfft)) for ch in seg], 0)
        A[t_i, valid] = np.maximum.reduceat(S, idx)[::2]
    return A, win


def partial_freqs(xs, f0, B, kmax, t0=0.1, t1=3.0, fmax=12000.0):
    """measured partial frequencies from one long Hann FFT (power averaged over the signals); nan where weak"""
    nf = 1 << 21; hz = FS / nf
    P = 0
    for x in xs:
        seg = x[int(t0 * FS):int(t1 * FS)]; P = P + np.abs(np.fft.rfft(seg * np.hanning(len(seg)), nf)) ** 2
    lP = np.log(P + 1e-30); top = P.max()
    f = np.full(kmax, np.nan); fm = []
    for k in range(1, kmax + 1):
        if len(fm) >= 4 and k > 4:
            ks = np.array([a for a, _ in fm[-8:]], float); fs_ = np.array([b for _, b in fm[-8:]])
            c = np.polyfit(ks ** 2, (fs_ / ks) ** 2, 1)
            fp = k * np.sqrt(max(np.polyval(c, k * k), 1e-6))
            fb = k * f0 * np.sqrt(1 + B * k * k)
            if not np.isfinite(fp) or abs(fp / fb - 1) > 0.15: fp = fb
        else:
            fp = k * f0 * np.sqrt(1 + B * k * k)
        if fp > fmax: break
        w = 0.3 * f0
        lo, hi = int((fp - w) / hz), int((fp + w) / hz) + 1
        i = lo + int(np.argmax(P[lo:hi]))
        a, b, c_ = lP[i - 1], lP[i], lP[i + 1]
        d = 0.5 * (a - c_) / (a - 2 * b + c_) if (a - 2 * b + c_) != 0 else 0.0
        if P[i] < top * 1e-7: continue
        fq = (i + d) * hz
        if abs(1200 * np.log2(fq / fp)) > 60 or (fm and fq < fm[-1][1] + 0.5 * f0 * (k - fm[-1][0])):
            continue
        f[k - 1] = fq
        if P[i] > top * 1e-6: fm.append((k, fq))
    return f


def pitch_fit(fk, w, m, kmax):
    k = np.arange(1, len(fk) + 1); ok = np.isfinite(fk) & (k <= kmax) & (w > 0)
    c = cents(fk[ok] / k[ok], f_et(m))
    return float((w[ok] * c).sum() / w[ok].sum())


def one_key(args):
    sd, m = args
    nm = name(m)
    xr = read(sd / f'{nm}v12.wav'); xr = xr[:, onset_of(xr):]
    f0, B = fit_fB(xr, f_et(m))
    A = np.zeros((len(KEEP), NT, KM)); fks, fdoms = {}, {}
    for li, L in enumerate(KEEP):
        x = read(sd / f'{nm}v{L}.wav'); x = x[:, onset_of(x):].astype(float)
        a, win = track(x[:1], f0, B)
        a = a[:, :KM] * 2 / win.sum()
        A[li] = 20 * np.log10(np.maximum(a, 1e-9))
        if L in FLAY:
            xx = np.pad(x, ((0, 0), (0, max(0, int(3.2 * FS) - x.shape[1]))))
            fk = partial_freqs([xx[0], xx[1]], f0, B, KM)
            T = frame_times(); sel = (T >= 0.1) & (T <= 1.0)
            e = (a[sel] ** 2).mean(0); e[~np.isfinite(fk)] = 0
            fdoms[L] = f_et(m) * 2 ** (pitch_fit(fk, e, m, 12) / 1200); fks[L] = fk
    print(nm, f'f0 {f0:.3f} ({float(cents(f0, f_et(m))):+.1f} c) B {B:.2e}', flush=True)
    return m, f0, B, A, fks, fdoms


def main():
    sd, out = Path(sys.argv[1]), sys.argv[2]
    regs = parse_sfz(sd.parent / 'SalamanderGrandPianoV3.sfz')
    vel = np.zeros(16)
    for r in regs:
        if r['note'] == 'C4': vel[r['layer'] - 1] = (r['lovel'] + r['hivel']) / 2 / 127
    lo = np.zeros(16, int); hi = np.zeros(16, int)
    for r in regs:
        if r['note'] == 'C4': lo[r['layer'] - 1] = r['lovel']; hi[r['layer'] - 1] = r['hivel']
    with Pool(8) as p:
        res = p.map(one_key, [(sd, m) for m in KEYS])
    np.savez(out, keys=np.array(KEYS), keep=np.array(KEEP), vel=vel, lovel=lo, hivel=hi, T=frame_times(),
             f0=np.array([r[1] for r in res]), B=np.array([r[2] for r in res]),
             A=np.stack([r[3] for r in res]).astype(np.float32),
             fk=np.stack([np.stack([r[4][L] for L in FLAY]) for r in res]),
             fdom=np.array([[r[5][L] for L in FLAY] for r in res]))


if __name__ == '__main__':
    main()
