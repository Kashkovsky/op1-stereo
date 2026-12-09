"""LUDWIG's float reference model: the voice the owner listened to (OP1-Emulator run/drift-piano-2026-11-14:
bass/voice.py osc, keynet/audio.py render and tuning, keynet/resamp/chrom5.py render_ts / wrap_ts, keynet/listen.py
splice), copied here so gen_data.py can bake the splice constants (start phase, correlation, pull) and the zone gain,
and so the plugin's integer output can be compared with it. Float, host only.

render_ts: per-partial dB keyframes (the 44 of KF) -> per block amplitudes (linear in block age, the keyframe time axis
divided by r), one TL-point table a 128-sample block at 88.2 kHz from the partials at their slots with each one's
offset from the slot as a phase rotation, linear interpolation, the old table crossfaded into the new over the block,
the DC blocker, 2:1 to 44.1 kHz (resample_poly). wrap_ts: the sample's attack (Ls = 50 / 40 / 30 ms below C3 / C6 /
above) resampled by r, a 10 ms power-normalised crossfade into the synth, the start phase picked by correlation at
the splice (64 steps), the synth pulled to the splice's level and relaxed over 100 ms, an 80 ms release.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import numpy as np
from scipy.signal import lfilter, resample_poly

FS, FE, BLK = 44100, 88200, 128
BS = BLK / FE
REL = 0.08
FB = np.array([j if j < 64 else 64 + (j - 64) * 8 for j in range(320)])          # block of each analysis frame
KF = np.array([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 13, 15, 18, 21, 25, 29, 35, 41, 47, 56, 64, 66, 67, 69, 71, 74, 77, 81,
               85, 90, 96, 102, 110, 120, 131, 143, 158, 176, 196, 220, 248, 281, 319])   # the 44 keyframes (frames)
FMAX = 12000.0


def f_et(m): return 440.0 * 2 ** ((np.asarray(m, float) - 69) / 12)
def TL_of(m): return 256 if m < 60 else 128
def splice_len(m): return 0.050 if m < 48 else 0.040 if m < 84 else 0.030


def n_partials(m, f0, B):
    k = np.arange(1, 128); fk = k * f0 * np.sqrt(1 + B * k * k)
    ok = (np.round(fk / f0) < TL_of(m) // 2) & (fk < FMAX)
    return int(max(1, np.nonzero(ok)[0].max() + 1)) if ok.any() else 1


def osc(f, comps, nb, TL=128, pos0=0.0):
    """comps: (slots [J] int, W [nb, J] complex, d [J] Hz) -> 44.1 kHz float"""
    slots, W, d = comps
    tb = (np.arange(nb) + 1) * BS
    X = np.zeros((nb, TL // 2 + 1), complex)
    ok = (slots >= 1) & (slots < TL // 2)
    Wd = W[:, ok] * np.exp(2j * np.pi * np.outer(tb, d[ok]))
    np.add.at(X, (slice(None), slots[ok]), Wd * (TL / 2))
    T = np.fft.irfft(X, TL, axis=1)
    T = np.concatenate([T, T[:, :1]], 1)
    n = nb * BLK
    pos = (pos0 + np.arange(n) * f / FE * TL) % TL
    i0 = pos.astype(int); fr = pos - i0
    b = np.arange(n) // BLK; w = ((np.arange(n) % BLK) + 1) / BLK
    bp = np.maximum(b - 1, 0)
    new = T[b, i0] * (1 - fr) + T[b, i0 + 1] * fr
    old = T[bp, i0] * (1 - fr) + T[bp, i0 + 1] * fr
    y = np.where(b == 0, new, old * (1 - w) + new * w)
    z = lfilter([1.0], [1.0, -(1 - 1 / 512)], y)
    y = y - np.concatenate([[0.0], z[:-1]]) * (1 - 1 / 512) / 512 - y / 512
    return resample_poly(y, 1, 2)


def render_ts(m, fp, h, dbk, d_, r, TL=None, nb=None, pos0=0.0, ph0=None):
    """ph0: each partial's start phase (radians, as the engine's per-partial start phase; pos0 then 0), else the
    fixed pattern (+-i by slot parity) at pos0"""
    TL = TL or TL_of(m); N = dbk.shape[1]
    sec = d_ + 6 * REL; nb = nb or int(np.ceil(sec * FE / BLK)) + 2; n = int(round(sec * FS))
    hb = h[:N]; slots = np.round(hb).astype(int); off = (hb - slots) * fp
    keep = (slots >= 1) & (slots < TL // 2) & (hb * fp < 20000)
    xb = FB[KF].astype(float) / r; b = np.arange(nb, dtype=float)
    Am = np.stack([np.interp(b, xb, dbk[:, k]) for k in range(N)], 1)
    amp = 10 ** (Am[:, keep] / 20)
    ph = np.where(slots[keep] % 2 == 1, 1, -1) * -1j if ph0 is None else np.exp(1j * np.asarray(ph0[:N], float)[keep])
    y = osc(fp, (slots[keep], amp * ph[None, :], off[keep]), nb, TL, pos0)[:n]
    y = np.pad(y, (0, max(0, n - len(y))))
    t = np.arange(n) / FS
    return y * np.where(t >= d_, np.exp(-(t - d_) / REL), 1.0)


def snippet(x, r, n):
    return np.interp(np.arange(n) * r, np.arange(len(x)), x)


def splice_search(m, fp, h, dbk, x, r):
    """the start phase (k / 64 of a table), correlation and pull of wrap_ts"""
    Ls = splice_len(m); xf = 0.010; a0, a1 = int((Ls - xf) * FS), int(Ls * FS)
    sn = snippet(x, r, a1)
    best = (-2, 0.0); TL = TL_of(m); nbs = int(np.ceil((Ls + 0.004) * 88200 / 128)) + 2
    for k in range(64):
        pos0 = k * TL / 64
        y = render_ts(m, fp, h, dbk, Ls + 0.01, r, TL=TL, nb=nbs, pos0=pos0)[:a1]
        u, v = y[a0:a1], sn[a0:a1]; rho = float((u * v).sum() / (np.sqrt((u * u).sum() * (v * v).sum()) + 1e-20))
        if rho > best[0]: best = (rho, pos0, k, y)
    rho, pos0, k, y = best
    b0 = max(0, a1 - max(a1 - a0, int(FS / fp)))
    g = float(np.clip(np.sqrt((sn[b0:a1] ** 2).mean() / ((y[b0:a1] ** 2).mean() + 1e-20)), 0.5, 2.0))
    return k, rho, g


def wrap_ts(m, fp, h, dbk, x, r, hold, k=None):
    """the whole note (k: a baked start phase, else searched)"""
    Ls = splice_len(m); xf = 0.010; a0, a1 = int((Ls - xf) * FS), int(Ls * FS)
    sn = snippet(x, r, a1)
    if k is None: k, rho, g = splice_search(m, fp, h, dbk, x, r)
    else: k, rho, g = k
    TL = TL_of(m); pos0 = k * TL / 64
    y = render_ts(m, fp, h, dbk, hold, r, pos0=pos0); n = len(y); t = np.arange(n) / FS
    y = y * (1 + (g - 1) * np.exp(-np.maximum(t - Ls, 0) / 0.1))
    u = np.clip((t - (Ls - xf)) / xf, 0, 1); rh = max(rho, 0.0)
    wn = 1 / np.sqrt((1 - u) ** 2 + u ** 2 + 2 * rh * (1 - u) * u)
    s = np.zeros(n); s[:a1] = sn
    rel = np.where(t >= hold, np.exp(-(t - hold) / 0.08), 1.0)
    return (s * (1 - u) * wn) * rel + y * u * wn


XC = 0.010                                                                          # the crossfade


def dcb_arg(f):
    """the phase (radians) of the oscillator's DC blocker (y - z/512, z += y - z/512, 88.2 kHz) at f Hz"""
    a = 1 - 1 / 512; e = np.exp(-2j * np.pi * np.asarray(f, float) / FE)
    return np.angle(a * (1 - e) / (1 - a * e))


def fit_phases(m, fp, h, N, x):
    """each partial's phase in the excerpt x (44.1 kHz, the sampled key's own, r = 1) at its measured frequency h x fp:
    least squares over the excerpt's last max(10 ms, 2 periods) (weight 1 over the crossfade, 0.3 before), lightly
    regularised; returned at the crossfade's centre tc = Ls - 5 ms (radians, cos phase), the DC blocker's phase taken
    off (what the engine's partial must start as), and the fitted amplitudes"""
    Ls = splice_len(m); b = int(Ls * FS); a = max(b - max(int(XC * FS), int(np.ceil(2 * FS / fp))), int(0.003 * FS))
    tc = b - XC * FS / 2
    f = np.asarray(h[:N], float) * fp; ok = f < 0.45 * FS
    t = (np.arange(a, b) - tc) / FS
    A = np.concatenate([np.cos(2 * np.pi * np.outer(t, f[ok])), -np.sin(2 * np.pi * np.outer(t, f[ok]))], 1)
    w = np.where(np.arange(a, b) >= b - int(XC * FS), 1.0, 0.3)
    Aw = A * w[:, None]; yw = x[a:b] * w
    lam = 1e-3 * (Aw ** 2).sum() / A.shape[1]
    c = np.linalg.solve(Aw.T @ Aw + lam * np.eye(A.shape[1]), Aw.T @ yw)
    z = c[:ok.sum()] + 1j * c[ok.sum():]
    ph = np.zeros(N); amp = np.zeros(N)
    ph[ok] = np.angle(z) - dcb_arg(f[ok]); amp[ok] = np.abs(z)
    return ph, amp, (a, b, A @ c)


def nx_of(m_donor, r):
    """the played note's sample (88.2 kHz) where the donor's crossfade centre falls: (2 Ls_d - 441) / r"""
    return (2 * int(splice_len(m_donor) * FS) - int(XC * FS)) / r


def start_phases(m, fp, h, N, phc, nx, s8=256):
    """the engine's per-partial start phase (radians) from the stored centre phases phc: the partial reaches phc at
    played sample nx; its rate is h' fp (STRETCH s8 / 256 scales h - n), the slot offset seen one sample late (the
    table crossfade)"""
    n = np.arange(1, N + 1); hs = n + (np.asarray(h[:N], float) - n) * s8 / 256
    d = (hs - np.round(hs)) * fp
    return phc[:N] - 2 * np.pi * hs * fp / FE * nx - 2 * np.pi * d / FE


def splice_phased(m, fp, h, dbk, x, r, ph0):
    """correlation and pull of the phase-matched splice (wrap_ts's, at the engine's start phases ph0)"""
    Ls = splice_len(m); a0, a1 = int((Ls - XC) * FS), int(Ls * FS)
    sn = snippet(x, r, a1); TL = TL_of(m); nbs = int(np.ceil((Ls + 0.004) * 88200 / 128)) + 2
    y = render_ts(m, fp, h, dbk, Ls + 0.01, r, TL=TL, nb=nbs, ph0=ph0)[:a1]
    u, v = y[a0:a1], sn[a0:a1]; rho = float((u * v).sum() / (np.sqrt((u * u).sum() * (v * v).sum()) + 1e-20))
    b0 = max(0, a1 - max(a1 - a0, int(FS / fp)))
    g = float(np.clip(np.sqrt((sn[b0:a1] ** 2).mean() / ((y[b0:a1] ** 2).mean() + 1e-20)), 0.5, 2.0))
    return rho, g
