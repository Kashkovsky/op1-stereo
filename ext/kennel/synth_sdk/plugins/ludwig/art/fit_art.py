#!/usr/bin/env python3
"""LUDWIG screen art (artist: Rackes, op-forums): fits the parametric description art/ludwig_art.json to the PNG
../ludwig-art.png and its trace art/ludwig_trace.svg, and writes art/ludwig_head.svg (the head's strokes only).

    python3 synth_sdk/plugins/ludwig/art/fit_art.py

Units: screen units (320 x 160; the PNG is 320 x 160 px, so 1 unit = 1 px, pixel centres at +0.5). Angles in degrees,
clockwise on screen (y down). Needs numpy, scipy, PIL.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import re
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage as ndi
from scipy.optimize import least_squares

HERE = Path(__file__).resolve().parent
PNG = HERE.parent / 'ludwig-art.png'
TRACE = HERE / 'ludwig_trace.svg'
RED, BLUE, GREEN, WHITE = '#FF3A5D', '#4D9EFF', '#00ED95', '#FFFFFF'
EDGE_MIN = 4                                           # green pixels in a column that make it part of a vertical edge
MARGIN = (2, 3, 318, 138)                              # x0, y0, x1, y1: where essential art stays on the OLED


def load():
    a = np.asarray(Image.open(PNG).convert('RGB')).astype(float)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    m = dict(
        red=(r > 110) & (r - g > 40) & (r - b > 20) & (g < 150),
        green=(g > 90) & (g - r > 50) & (b < 200),
        blue=(b > 200) & (r < 150) & (g > 100) & (g < 200),
        white=(a.min(2) > 150) & (a.max(2) - a.min(2) < 40))
    return a, m


def sq_dist(P, sq):
    cx, cy, h, t = sq
    c, s = np.cos(np.deg2rad(t)), np.sin(np.deg2rad(t))
    d = P - [cx, cy]
    u, v = d[:, 0] * c + d[:, 1] * s, -d[:, 0] * s + d[:, 1] * c
    ax, ay = np.abs(u), np.abs(v)
    return np.where((ax <= h) & (ay <= h), h - np.maximum(ax, ay),
                    np.hypot(np.maximum(ax - h, 0), np.maximum(ay - h, 0)))


def fit_squares(mask):
    ys, xs = np.where(mask)
    P = np.c_[xs + .5, ys + .5]
    init = [[151.5, 77.5, 66, 0], [151.5, 77.5, 58, 7], [151.5, 77.5, 48.5, 19], [151.5, 77.5, 39, 33]]
    K = len(init)

    def res(x):
        D = np.stack([sq_dist(P, x[4 * i:4 * i + 4]) for i in range(K)])
        return np.minimum(D.min(0), 2.5)
    x = np.array(init, float).ravel()
    for _ in range(3):
        x = least_squares(res, x, loss='soft_l1', f_scale=0.5).x
    return x.reshape(K, 4)


def polylines(svg, colour):
    out = []
    for line in svg.splitlines():
        if f'stroke="{colour}"' in line:
            m = re.search(r'points="([^"]+)"', line)
            if m:
                out.append(np.array([[float(v) for v in p.split(',')] for p in m.group(1).split()]))
            else:
                m = re.search(r'x1="([\d.]+)" y1="([\d.]+)" x2="([\d.]+)" y2="([\d.]+)"', line)
                if m:
                    v = [float(q) for q in m.groups()]
                    out.append(np.array([v[:2], v[2:]]))
    return out


def dense(pl, step=0.25):
    pts = []
    for p in pl:
        for a, b in zip(p[:-1], p[1:]):
            n = max(int(np.hypot(*(b - a)) / step), 1)
            pts.extend(a + (b - a) * k / n for k in range(n + 1))
    return np.array(pts)


def head_polygon(m):
    """The head's silhouette (hair + face), outermost radius per angle from the centre of the filled head: what hides
    the red squares and nothing else."""
    k = (m['white'] | m['blue']).copy()
    k[:, :105] = False
    k[:, 203:] = False
    k = ndi.binary_dilation(k, iterations=2)
    fill = ndi.binary_fill_holes(ndi.binary_closing(k, iterations=3))
    cy, cx = ndi.center_of_mass(fill)
    ys, xs = np.where(fill)
    ang = np.arctan2(ys + .5 - cy, xs + .5 - cx)
    rad = np.hypot(ys + .5 - cy, xs + .5 - cx)
    poly = []
    for t in np.linspace(-np.pi, np.pi, 73)[:-1]:
        sel = np.abs(np.angle(np.exp(1j * (ang - t)))) < np.deg2rad(2.5)
        r = rad[sel].max()
        poly.append([round(cx + r * np.cos(t), 2), round(cy + r * np.sin(t), 2)])
    return poly


def in_poly(p, poly):
    x, y = p
    inside = False
    n = len(poly)
    for i in range(n):
        x0, y0 = poly[i]
        x1, y1 = poly[(i + 1) % n]
        if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
            inside = not inside
    return inside


def outline_pts(sq, step=0.25):
    cx, cy, h, t = sq
    c, s = np.cos(np.deg2rad(t)), np.sin(np.deg2rad(t))
    out = []
    for k in np.arange(0, 8 * h, step):
        side, f = int(k // (2 * h)), k % (2 * h)
        u, v = [(-h + f, -h), (h, -h + f), (h - f, h), (-h, h - f)][side]
        out.append((cx + u * c - v * s, cy + u * s + v * c))
    return np.array(out)


def wave_side(m, a, x0, x1, base=77.6):
    """One half of the wave as a square wave: edge x positions and the plateau level before each edge plus the last
    one (n edges -> n + 1 levels), plus the tip (the end that points at the head)."""
    g = m['green']
    S = np.clip(a[..., 1] / 237.0, 0, 1) * g
    cols = np.arange(x0, x1)
    cnt = g[:, x0:x1].sum(0)
    groups = []                                        # edge columns: a vertical run is >= 5 px
    for c, n in zip(cols, cnt):
        if n >= EDGE_MIN:
            if groups and c - groups[-1][-1] <= 1:
                groups[-1].append(c)
            else:
                groups.append([c])
    edges = []
    for gr in groups:
        w = np.array([S[:, c].sum() for c in gr])
        edges.append(float((np.array(gr) + .5) @ w / w.sum()))
    bounds = [x0 - 1.0] + edges + [x1 + 1.0]
    plat = []                                          # (rows, weights) of the plateau columns between edges
    for i in range(len(bounds) - 1):
        lo, hi = bounds[i] + 1.4, bounds[i + 1] - 1.4
        cs = [c for c in cols if lo <= c + .5 <= hi]
        ys, w = [], []
        for c in cs:
            r = np.where(g[:, c])[0]
            ys += list(r + .5)
            w += list(S[r, c])
        plat.append((np.array(ys), np.array(w)))
    n = len(edges)
    top = [None] * (n + 1)                             # True: a top plateau (small y)
    for i, (ys, w) in enumerate(plat):
        if 0 < i < n and len(ys) and abs(np.median(ys) - base) > 1.2:
            top[i] = bool(np.median(ys) < base)
    for i in range(n + 1):                             # no columns (the ends, the tiny ones): alternate
        if top[i] is None:
            for k in (i - 1, i + 1):
                if 0 <= k <= n and top[k] is not None:
                    top[i] = not top[k]
                    break
    levels = []
    for i, (ys, w) in enumerate(plat):
        if top[i] is None:
            levels.append(base)
        elif len(ys):
            ex = ys.min() if top[i] else ys.max()
            k = np.abs(ys - ex) < 2.0
            levels.append(float(np.average(ys[k], weights=w[k])))
        else:                                          # an end plateau without columns: the edge's own extreme row
            gr = groups[0 if i == 0 else -1]
            r = np.where(g[:, gr[0]:gr[-1] + 1].any(1))[0]
            levels.append(float(r.min() + 0.75 + 0.5 if top[i] else r.max() + 0.5 - 0.75 + 0.5))
    tipx = x0 + int(np.where(cnt > 0)[0].min()) if x0 < 150 else None
    cx = np.where(cnt > 0)[0]
    first, last = x0 + cx.min(), x0 + cx.max()
    return edges, levels, [bool(t) if t is not None else None for t in top], (int(first), int(last)), S, g


def main():
    a, m = load()
    svg = TRACE.read_text()
    out = {'source': 'ludwig-art.png (Rackes, op-forums; panel crop 359,919,679,1079 of the owner\'s sheet 8.png)',
           'units': 'screen units, 320 x 160, 1 unit = 1 px; angles in degrees clockwise on screen (y down)'}
    out['colors'] = {'red': RED, 'green': GREEN, 'blue': BLUE, 'white': WHITE}
    # ---- squares
    X = fit_squares(m['red'])
    tr = dense(polylines(svg, RED))
    D = np.stack([sq_dist(tr, s) for s in X])
    near, d = D.argmin(0), D.min(0)
    ys, xs = np.where(m['red'])
    Pm = np.c_[xs + .5, ys + .5]
    Dm = np.stack([sq_dist(Pm, s) for s in X])
    poly = head_polygon(m)
    sqs = []
    for i, (cx, cy, h, t) in enumerate(X):
        sel = (near == i) & (d < 3.0)
        selm = (Dm.argmin(0) == i) & (Dm.min(0) < 2.0)
        sqs.append({'cx': round(float(cx), 2), 'cy': round(float(cy), 2), 'half': round(float(h), 2),
                    'angle': round(float(t), 2), 'stroke': 1.5, 'color': RED,
                    'trace_residual': {'median': round(float(np.median(d[sel])), 2), 'max': round(float(d[sel].max()), 2),
                                       'p95': round(float(np.percentile(d[sel], 95)), 2), 'samples': int(sel.sum())},
                    'pixel_residual': {'median': round(float(np.median(Dm.min(0)[selm])), 2),
                                       'max': round(float(Dm.min(0)[selm].max()), 2), 'pixels': int(selm.sum())}})
    out['squares'] = sqs
    out['squares_note'] = ('draw order: outer first; all four share one centre within 0.1 (mean cx,cy below); the '
                           'head (head.hide_polygon) hides them, the green wave is drawn over them')
    out['squares_centre'] = [round(float(X[:, 0].mean()), 2), round(float(X[:, 1].mean()), 2)]
    # how well "outside the head polygon" predicts where the red outline has ink
    dt = ndi.distance_transform_edt(~m['red'])
    agree = tot = 0
    for s in X:
        for p in outline_pts(s, 0.5):
            if 0 <= p[0] < 320 and 0 <= p[1] < 160:
                vis = dt[int(p[1]), int(p[0])] < 1.3
                agree += vis == (not in_poly(p, poly))
                tot += 1
    out['head'] = {'colors': {'face': BLUE, 'hair': WHITE}, 'svg': 'ludwig_head.svg', 'hide_polygon': poly,
                   'hide_polygon_agreement': round(agree / tot, 3)}
    # ---- head svg: blue and white strokes of the trace, own element each
    lines = [l for l in svg.splitlines() if f'stroke="{BLUE}"' in l or f'stroke="{WHITE}"' in l]
    head = svg.splitlines()[0] + '\n' + '\n'.join(lines) + '\n</svg>\n'
    (HERE / 'ludwig_head.svg').write_text(head)
    # ---- wave
    wv = {'color': GREEN, 'stroke': 1.5}
    for name, (x0, x1) in (('left', (34, 106)), ('right', (199, 272))):
        e, lv, top, (first, last), S, g = wave_side(m, a, x0, x1)
        tipcol = last if name == 'left' else first     # the end towards the head
        r = np.where(g[:, tipcol])[0]
        tip = [round(float(tipcol + (1.0 if name == 'left' else 0.0)), 2), round(float(np.average(r + .5, weights=S[r, tipcol])), 2)]
        wv[name] = {'edges_x': [round(v, 2) for v in e], 'levels_y': [round(v, 2) for v in lv],
                    'top_plateau': top, 'tip': tip, 'x_range': [first, last + 1]}
    L, R = wv['left'], wv['right']
    wv['baseline_y'] = round(float(np.mean([L['tip'][1], R['tip'][1]])), 2)
    out['wave'] = wv
    # ---- extents (ink, with the stroke's half width): as drawn, and for the squares at every angle
    def bbox(mask):
        ys, xs = np.where(mask)
        return [int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1]
    hd = m['white'] | m['blue']
    hd[:, :105] = False
    hd[:, 203:] = False
    ext = {'ink_px_bbox': {'squares_red': bbox(m['red']), 'head': bbox(hd), 'wave': bbox(m['green'] & (np.arange(320) < 105)[None, :] | m['green'] & (np.arange(320) > 200)[None, :])},
           'margin': list(MARGIN)}
    rot = []
    for sq in sqs:
        r = sq['half'] * 2 ** 0.5 + sq['stroke'] / 2
        rot.append({'half': sq['half'], 'half_diagonal': round(sq['half'] * 2 ** 0.5, 2),
                    'bbox_all_angles': [round(sq['cx'] - r, 2), round(sq['cy'] - r, 2),
                                        round(sq['cx'] + r, 2), round(sq['cy'] + r, 2)]})
    ext['squares_all_angles'] = rot
    ext['squares_as_drawn'] = [[round(sq['cx'] - sq['half'] - .75, 2), round(sq['cy'] - sq['half'] - .75, 2),
                                round(sq['cx'] + sq['half'] + .75, 2), round(sq['cy'] + sq['half'] + .75, 2)]
                               if abs(sq['angle']) < 1 else None for sq in sqs]
    def over(b):                                       # how far a box sticks out of the margin (0: inside)
        return {'left': round(max(MARGIN[0] - b[0], 0), 2), 'top': round(max(MARGIN[1] - b[1], 0), 2),
                'right': round(max(b[2] - MARGIN[2], 0), 2), 'bottom': round(max(b[3] - MARGIN[3], 0), 2)}
    ext['exceeds_margin'] = {'outer_square_as_drawn': over(ext['squares_as_drawn'][0]),
                             'squares_all_angles': [over(r['bbox_all_angles']) for r in rot],
                             'head': over(ext['ink_px_bbox']['head']), 'wave': over(ext['ink_px_bbox']['wave'])}
    out['extents'] = ext
    Path(HERE / 'ludwig_art.json').write_text(json.dumps(out, indent=1))
    print(json.dumps({k: out[k] for k in ('squares', 'squares_centre')}, indent=1))
    print('head agreement', out['head']['hide_polygon_agreement'])
    print(json.dumps(wv))


if __name__ == '__main__':
    main()
