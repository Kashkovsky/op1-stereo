#!/usr/bin/env python3
"""LUDWIG screen art check. The art is by Rackes (op-forums), handed to us as a PNG panel (../ludwig-art.png).

Rebuilds art/ludwig_param.svg from the fitted parameters (ludwig_art.json: the four red squares, hidden where the head's
silhouette covers them; ludwig_head.svg: the head's strokes as traced; the green wave redrawn from its edge x positions
and plateau levels), renders 4x previews of the trace and the parametric drawing, and compares them with art_compare.

    python3 synth_sdk/plugins/ludwig/art/check.py
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[2]
sys.path.insert(0, str(SDK / 'display'))
sys.path.insert(0, str(SDK / 'harness'))
import svgart                                          # noqa: E402


def in_poly(p, poly):
    x, y = p
    inside = False
    for i in range(len(poly)):
        (x0, y0), (x1, y1) = poly[i], poly[(i + 1) % len(poly)]
        if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
            inside = not inside
    return inside


def square_pieces(sq, hide, step=0.1):
    """The visible pieces of a square's outline (outside the hide polygon): each side is cut where it enters / leaves
    the polygon; runs that meet at a corner are joined into one polyline"""
    cx, cy, h, t = sq['cx'], sq['cy'], sq['half'], math.radians(sq['angle'])
    c, s = math.cos(t), math.sin(t)
    loc = [(-h, -h), (h, -h), (h, h), (-h, h)]
    P = [(cx + u * c - v * s, cy + u * s + v * c) for u, v in loc]
    n = int(2 * h / step)
    runs = []                                          # per side: [(f0, f1)] visible parameter ranges 0..n
    for k in range(4):
        a, b = P[k], P[(k + 1) % 4]
        vis = [not in_poly((a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n), hide) for i in range(n + 1)]
        r, st = [], None
        for i, v in enumerate(vis):
            if v and st is None:
                st = i
            if (not v or i == n) and st is not None:
                r.append((st, i if v else i - 1))
                st = None
        runs.append(r)

    def pt(k, i):
        a, b = P[k], P[(k + 1) % 4]
        return (a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n)
    chains = []
    for k in range(4):
        for f0, f1 in runs[k]:
            chains.append([pt(k, f0), pt(k, f1), k, f0 == 0, f1 == n])
    merged = []
    for ch in chains:                                  # join a run that ends at a corner to the next side's start
        if merged and merged[-1][4] and ch[3] and merged[-1][2] + 1 == ch[2]:
            merged[-1][5].append(ch[1])
            merged[-1][2], merged[-1][4] = ch[2], ch[4]
        else:
            merged.append([ch[0], ch[1], ch[2], ch[3], ch[4], [ch[0], ch[1]], ch[3]])
    if len(merged) > 1 and merged[0][6] and merged[-1][4] and merged[-1][2] == 3:   # through the start corner
        last = merged.pop()
        merged[0][5] = last[5] + merged[0][5][1:]
    elif len(merged) == 1 and merged[0][6] and merged[0][4] and merged[0][2] == 3:
        merged[0][5].append(merged[0][5][1])
    return [m[5] for m in merged]


def wave_points(side, name):
    e, lv, tip = side['edges_x'], side['levels_y'], side['tip']
    pts = []
    if name == 'right':
        pts.append(tuple(tip))
        pts.append((e[0], lv[0]))
    for i, x in enumerate(e):
        if name == 'left' and i == 0:
            pts.append((x, lv[0]))
        pts.append((x, lv[i]) if i else (x, lv[0]))
        pts.append((x, lv[i + 1]))
    if name == 'left':
        pts.append(tuple(tip))
    return pts


def build():
    art = json.loads((HERE / 'ludwig_art.json').read_text())
    hide = art['head']['hide_polygon']
    out = []
    for sq in art['squares']:
        for pc in square_pieces(sq, hide):
            if len(pc) > 1:
                out.append(svgart.shape(pc, sq['color'], sq['stroke']))
    out += [l for l in (HERE / 'ludwig_head.svg').read_text().splitlines() if l.startswith('<')
            and not l.startswith('<svg') and not l.startswith('</svg')]
    w = art['wave']
    for name in ('left', 'right'):
        out.append(svgart.shape(wave_points(w[name], name), w['color'], w['stroke']))
    head = '<svg version="1.1" xmlns="http://www.w3.org/2000/svg" width="320px" height="160px" viewBox="0 0 320 160">'
    (HERE / 'ludwig_param.svg').write_text(head + '\n' + '\n'.join(out) + '\n</svg>\n')


def preview(svg, png, scale=4.0):
    import oprender
    oprender.render({'svg': str(svg)}, scale, False).png(str(png))


def main():
    build()
    preview(HERE / 'ludwig_trace.svg', HERE / 'preview_trace.png')
    preview(HERE / 'ludwig_param.svg', HERE / 'preview_param.png')
    r = subprocess.run([sys.executable, str(SDK / 'display' / 'art_compare.py'), str(HERE / 'ludwig_trace.svg'),
                        str(HERE / 'ludwig_param.svg'), '--overlay', str(HERE / 'compare.png'),
                        '--json', str(HERE / 'compare.json')], capture_output=True, text=True)
    print(r.stdout + r.stderr)
    r = subprocess.run([sys.executable, str(SDK / 'harness' / 'svg_check.py'), str(HERE)], capture_output=True, text=True)
    print('svg_check:', (r.stdout + r.stderr).strip()[-300:])


if __name__ == '__main__':
    main()
