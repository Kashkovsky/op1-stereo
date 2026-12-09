#!/usr/bin/env python3
"""Make LUDWIG's screen from Rackes's art (ludwig-art.png, traced into art/): ludwig.svg (empty, as MOAI's: everything is
drawn by code, which keeps the screen's SVG out of R246's heap) and ludwig_geom.h (the head's strokes as a polyline
table, the squares, the wave and the head's silhouette for the live drawing).

    python3 gen_svg.py            (writes ludwig.svg and ludwig_geom.h; refuses ink outside x 2..318, y 3..138)

The art is the spec (docs/screen-art.md): the trace's coordinates at one scale (the panel is the 320 x 160 screen,
1:1), with two changes the firmware and the moving parts force, written down here and in README.md:
  1. LIFT: the whole drawing moves up 6.5 px, once (static head, squares, wave, silhouette together). The outer
     square's bottom edge reached y 144.4 (ink), under the OLED's lower margin (y 138); lifted, its ink spans
     y 4.5 .. 137.9.
  2. CENTRE: the whole drawing moves 8 px right, once (XSHIFT: head, squares, wave, silhouette together). The art's
     ink was centred on x ~152 of the 320 canvas (owner, on the unit: 9-10 px left on the 376 panel); now ~160.
  3. The squares turn (they follow the sound: ludwig_screen.c), each within the angles that keep its ink inside the
     margin: the outer square stays at the art's angle, the second rocks a few degrees, the third tens of degrees,
     the innermost turns freely. The limits are computed here.
The head is the trace's strokes (art/ludwig_head.svg) as they are, lifted, as a table of polylines (points in 1/64 px,
colour and width per stroke, in the SVG's drawing order) that ludwig_screen.c draws as raster lines; the squares are hidden behind the head by its
silhouette (art/ludwig_art.json head.hide_polygon, the fit's polygon) as rows of spans; the wave is redrawn from the
art's plateaus and edges (art/ludwig_art.json wave), so at rest the screen shows the art and while a note sounds the
plateaus follow the strings.
Art: Rackes (op-forums), handed over by the owner 2026-11-12 (PROVENANCE.md).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import json
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
LIFT = -6.5
XSHIFT = 8.0                       # centring: the art's ink centre was x ~152 of the 320 canvas; moved once so it is 160
X0, X1, Y0, Y1 = 2.0, 318.0, 3.0, 138.0
W_HALF = 0.75                      # half the 1.5 px stroke


def lift_svg(text):
    def fix_points(m):
        pts = []
        for pair in m.group(1).split():
            x, y = pair.split(',')
            pts.append(f'{float(x):g},{round(float(y) + LIFT, 2):g}')
        return 'points="' + ' '.join(pts) + '"'
    text = re.sub(r'points="([^"]*)"', fix_points, text)
    for a in ('y1', 'y2', 'cy', 'y'):
        text = re.sub(rf'\b{a}="([-0-9.]+)"', lambda m: f'{a}="{round(float(m.group(1)) + LIFT, 2):g}"', text)
    return text


def ink_y(text):
    ys = [float(p.split(',')[1]) for m in re.finditer(r'points="([^"]*)"', text) for p in m.group(1).split()]
    ys += [float(m.group(1)) for m in re.finditer(r'\by[12]="([-0-9.]+)"', text)]
    return min(ys) - W_HALF, max(ys) + W_HALF


def head_strokes(body):
    """the head's strokes in drawing order: (white 0/1, [(x, y) px])"""
    out, widths = [], {}
    for m in re.finditer(r'<(polyline|line)\b([^>]*)/?>', body):
        a = dict(re.findall(r'([\w-]+)="([^"]*)"', m.group(2)))
        if m.group(1) == 'polyline':
            pts = [tuple(map(float, q.split(','))) for q in a['points'].split()]
        else:
            pts = [(float(a['x1']), float(a['y1'])), (float(a['x2']), float(a['y2']))]
        white = {'#FFFFFF': 1, '#4D9EFF': 0}[a['stroke']]
        assert widths.setdefault(white, a['stroke-width']) == a['stroke-width']       # one width per colour
        assert a['stroke-linecap'] == 'round' and a['fill' if 'fill' in a else 'stroke'] in ('none', a['stroke'])
        out.append((white, [(x + XSHIFT, y) for x, y in pts]))
    assert widths == {0: '1.5', 1: '1.55'}, widths
    assert len(out) == len(re.findall(r'<(?:polyline|line)\b', body))
    return out


def square_range(cx, cy, h, base):
    """the angles (degrees, contiguous around base) at which the square's ink stays inside the margin"""
    def fits(a):
        r = h * (abs(math.cos(math.radians(a))) + abs(math.sin(math.radians(a)))) + W_HALF
        return cy - r >= Y0 and cy + r <= Y1 and cx - r >= X0 and cx + r <= X1
    if not fits(base):
        return base, base
    lo = hi = base
    while hi < base + 45 and fits(hi + 0.05):
        hi += 0.05
    while lo > base - 45 and fits(lo - 0.05):
        lo -= 0.05
    if hi >= base + 45 and lo <= base - 45:
        return None                                  # turns freely
    return lo, hi


def spans(poly, y):
    """x intervals of the polygon on the row y (even-odd)"""
    xs = []
    n = len(poly)
    for i in range(n):
        (x0, y0), (x1, y1) = poly[i], poly[(i + 1) % n]
        if (y0 <= y < y1) or (y1 <= y < y0):
            xs.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
    xs.sort()
    return [(xs[i], xs[i + 1]) for i in range(0, len(xs) - 1, 2)]


def main():
    art = json.loads((HERE / 'art' / 'ludwig_art.json').read_text())
    head = lift_svg((HERE / 'art' / 'ludwig_head.svg').read_text())
    body = head[head.index('>') + 1:head.rindex('</svg>')].strip()
    svg = ('<?xml version="1.0" encoding="utf-8"?>\n'
           '<svg version="1.1" id="Layer_1" xmlns="http://www.w3.org/2000/svg" x="0px" y="0px"\n'
           '\t width="320px" height="160px" viewBox="0 0 320 160">\n'
           '<!-- generated by gen_svg.py - empty: everything is drawn by code (ludwig_screen.c) -->\n</svg>\n')
    (HERE / 'ludwig.svg').write_text(svg)
    strokes = head_strokes(body)
    ylo, yhi = ink_y(body)
    bad = []
    xs = [x for _, p in strokes for x, _ in p]
    if min(xs) - W_HALF < X0 or max(xs) + W_HALF > X1:
        bad.append(f'head ink x {min(xs):.1f}..{max(xs):.1f}')
    if ylo < Y0 or yhi > Y1:
        bad.append(f'head ink y {ylo:.1f}..{yhi:.1f}')

    o = ['/* ludwig_geom.h: generated by gen_svg.py (do not edit). LUDWIG\'s live screen geometry from Rackes\'s art,',
         ' * lifted 6.5 px and moved 8 px right (README.md). Q10 screen units (320 x 160).',
         ' * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */',
         '#ifndef LUDWIG_GEOM_H\n#define LUDWIG_GEOM_H\n#include <stdint.h>']
    o.append('/* the head: %d strokes (%d points) in the SVG\'s drawing order. Points in 1/64 px, per stroke the count and the\n'
             ' * colour (1 white 1.55 px, 0 blue 1.5 px); round caps and joins in the art */' % (
                 len(strokes), sum(len(p) for _, p in strokes)))
    o.append('#define LW_HEAD_N %d' % len(strokes))
    o.append('static const uint8_t lw_head_n[LW_HEAD_N] = { ' + ', '.join(str(len(p)) for _, p in strokes) + ' };')
    o.append('static const uint8_t lw_head_white[LW_HEAD_N] = { ' + ', '.join(str(w) for w, _ in strokes) + ' };')
    o.append('static const int16_t lw_head_pt[][2] = {')
    flat = ['{%d,%d}' % (round(x * 64), round(y * 64)) for _, p in strokes for x, y in p]
    for i in range(0, len(flat), 12):
        o.append('  ' + ', '.join(flat[i:i + 12]) + ',')
    o.append('};')
    sq = art['squares']
    o.append('/* squares: centre x, y, half side (Q10), the art\'s angle and the allowed range (degrees x 16; free: lo > hi) */')
    o.append('typedef struct { int32_t cx, cy, h; int16_t base, lo, hi; } lw_sq_t;')
    o.append(f'#define LW_SQUARES {len(sq)}')
    o.append('static const lw_sq_t lw_sq[LW_SQUARES] = {')
    rep = []
    for s in sq:
        cx, cy, h, a = s['cx'] + XSHIFT, s['cy'] + LIFT, s['half'], s['angle']
        r = square_range(cx, cy, h, a)
        lo, hi = (1, 0) if r is None else (r[0], r[1])
        rep.append((round(h, 2), round(a, 2), 'free' if r is None else (round(lo, 2), round(hi, 2))))
        o.append(f'  {{ {round(cx * 1024)}, {round(cy * 1024)}, {round(h * 1024)}, {round(a * 16)}, {round(lo * 16)}, '
                 f'{round(hi * 16)} }},')
        rmax = h * (abs(math.cos(math.radians(a))) + abs(math.sin(math.radians(a)))) + W_HALF
        if cy - rmax < Y0 - 0.01 or cy + rmax > Y1 + 0.01:
            bad.append(f'square h={h:.1f} at its art angle: y {cy - rmax:.1f}..{cy + rmax:.1f}')
    o.append('};')
    # wave: plateaus per side (outer end first), the edges between them
    for side in ('left', 'right'):
        wv = art['wave'][side]
        ex = [x + XSHIFT for x in wv['edges_x']]
        lv = [y + LIFT for y in wv['levels_y']]
        tip = (wv['tip'][0] + XSHIFT, wv['tip'][1])
        if side == 'right':                          # outer end first: reverse
            ex, lv = ex[::-1], lv[::-1]
        o.append(f'#define LW_WAVE_{side.upper()}_N {len(lv)}')
        o.append(f'static const int32_t lw_wave_{side}_x[{len(ex)}] = {{ ' + ', '.join(str(round(x * 1024)) for x in ex) + ' };')
        o.append(f'static const int32_t lw_wave_{side}_y[{len(lv)}] = {{ ' + ', '.join(str(round(y * 1024)) for y in lv) + ' };')
        xr = wv['x_range']
        outer = (xr[0] if side == 'left' else xr[1]) + XSHIFT
        o.append(f'static const int32_t lw_wave_{side}_ends[3] = {{ {round(outer * 1024)}, {round(tip[0] * 1024)}, '
                 f'{round((tip[1] + LIFT) * 1024)} }};   /* outer x, tip x, tip y */')
        if outer - W_HALF < X0 or outer + W_HALF > X1:
            bad.append(f'wave end x {outer:.1f}')
        for y in lv:
            if y - W_HALF < Y0 or y + W_HALF > Y1:
                bad.append(f'wave level {y:.1f}')
    base = art['wave'].get('baseline_y', 77.5) + LIFT
    o.append(f'#define LW_WAVE_BASE {round(base * 1024)}')
    # head silhouette: spans per row (two at most), rows y0 .. y1
    poly = [(x + XSHIFT, y + LIFT) for x, y in art['head']['hide_polygon']]
    ys = [p[1] for p in poly]
    r0, r1 = int(math.floor(min(ys))), int(math.ceil(max(ys)))
    rows = []
    for y in range(r0, r1 + 1):
        sp = spans(poly, y + 0.5)[:2]
        while len(sp) < 2:
            sp.append((0, 0))
        rows.append(sp)
    o.append(f'#define LW_MASK_Y0 {r0}\n#define LW_MASK_ROWS {len(rows)}')
    o.append('static const int16_t lw_mask[LW_MASK_ROWS][4] = {   /* per row: two x spans (x0, x1), whole px x 4 */')
    o.append('  ' + ', '.join('{%d,%d,%d,%d}' % (round(a * 4), round(b * 4), round(c * 4), round(d * 4))
                              for (a, b), (c, d) in rows))
    o.append('};\n#endif')
    (HERE / 'ludwig_geom.h').write_text('\n'.join(o) + '\n')
    print('squares (half, art angle, range):', rep)
    print(f'head ink y {ylo:.2f}..{yhi:.2f}; mask rows {r0}..{r1}')
    if bad:
        print('REFUSED:', '; '.join(bad))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
