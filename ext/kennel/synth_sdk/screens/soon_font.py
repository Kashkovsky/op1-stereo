#!/usr/bin/env python3
"""The T2 demo's bold outline letters (screens/soon.c): writes soon_font.h.

The letters follow the "OP-1" wordmark the page already draws (soon.c sn_outline, owner 2026-11-15): cap height 90
design units (y -45..45, y down), strokes 18 thick (thin parts 12, as the 1's base), straight stems with square ends,
round parts as rounded rectangles whose outer corners are 25-27 and inner corners 7-9 (the P's bowl), the O an
elliptic ring. O, P, - and 1 are those shapes exactly. Each glyph is built as filled shapes added and cut away in
order, rasterised 8x, traced (OpenCV contours) and simplified to 0.35 design units, so the outline is what a union of
the shapes would be. The header stores, per character, its ink width and its contours in half design units.
    python3 synth_sdk/screens/soon_font.py [--sheet OUT.png]
Needs numpy and OpenCV (cv2).
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE)."""
import math
import sys
from pathlib import Path

import cv2
import numpy as np

K = 8                        # raster pixels a design unit
S = 18                       # stroke
CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -!.?"


def rrect(x0, y0, x1, y1, tl=0, tr=0, br=0, bl=0):
    pts = []
    for (cx, cy, r, a0) in ((x0 + tl, y0 + tl, tl, 180), (x1 - tr, y0 + tr, tr, 270),
                            (x1 - br, y1 - br, br, 0), (x0 + bl, y1 - bl, bl, 90)):
        if r <= 0:
            pts.append((cx, cy))
            continue
        for j in range(25):
            a = math.radians(a0 + 90 * j / 24)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def rect(x0, y0, x1, y1):
    return rrect(x0, y0, x1, y1)


def ell(cx, cy, rx, ry):
    return [(cx + rx * math.cos(2 * math.pi * j / 128), cy + ry * math.sin(2 * math.pi * j / 128)) for j in range(128)]


def para(xa, ya, xb, yb, w=S):
    """a stroke from (xa, ya) to (xb, yb) cut level at both ends, w thick across the stroke"""
    hw = w * math.hypot(xb - xa, yb - ya) / abs(yb - ya) / 2
    return [(xa - hw, ya), (xa + hw, ya), (xb + hw, yb), (xb - hw, yb)]


def poly(*p):
    return list(p)


# glyph: (ink width, [('+' | '-', polygon), ...]) in order; x from 0
G = {}
ring = lambda w: [('+', rrect(0, -45, w, 45, 25, 25, 25, 25)), ('-', rrect(S, -27, w - S, 27, 7, 7, 7, 7))]
G['O'] = (76, [('+', ell(38, 0, 38, 45)), ('-', ell(38, 0, 20, 27))])                  # the wordmark's O
G['P'] = (55, [('+', rect(0, -45, S, 45)), ('+', rrect(0, -45, 55, 5, 0, 25, 25, 0)),    # the wordmark's P
               ('-', rrect(S, -27, 37, -13, 0, 7, 7, 0))])
G['-'] = (30, [('+', rrect(0, -8, 30, 8, 4, 4, 4, 4))])                               # the wordmark's -
G['1'] = (38, [('+', poly((10, -45), (28, -45), (28, 33), (38, 33), (38, 45), (0, 45), (0, 33), (10, 33),
                          (10, -27), (0, -27), (0, -35)))])                            # the wordmark's 1
G['0'] = (58, ring(58))
G['Q'] = (76, [('+', ell(38, 0, 38, 45)), ('-', ell(38, 0, 20, 27)), ('+', para(44, 14, 66, 45))])
G['C'] = (56, ring(56) + [('-', rect(38, -9, 57, 9))])
G['G'] = (58, ring(58) + [('-', rect(40, -20, 59, -1)), ('+', rect(30, -1, 58, 17))])
G['D'] = (58, [('+', rrect(0, -45, 58, 45, 0, 25, 25, 0)), ('-', rrect(S, -27, 40, 27, 0, 7, 7, 0))])
G['U'] = (58, [('+', rrect(0, -45, 58, 45, 0, 0, 25, 25)), ('-', rrect(S, -46, 40, 27, 0, 0, 7, 7))])
G['J'] = (52, [('+', rrect(0, -45, 52, 45, 0, 0, 25, 25)), ('-', rrect(S, -46, 34, 27, 0, 0, 7, 7)),
               ('-', rect(-1, -46, S, 5))])
G['A'] = (58, [('+', rrect(0, -45, 58, 45, 25, 25, 0, 0)), ('-', rrect(S, -27, 40, -5, 7, 7, 0, 0)),
               ('-', rect(S, 13, 40, 46))])
G['B'] = (56, [('+', rrect(0, -45, 50, 9, 0, 27, 27, 0)), ('+', rrect(0, -9, 56, 45, 0, 27, 27, 0)),
               ('-', rrect(S, -27, 32, -9, 0, 9, 9, 0)), ('-', rrect(S, 9, 38, 27, 0, 9, 9, 0))])
G['R'] = (55, G['P'][1] + [('+', para(30, 5, 46, 45))])
G['E'] = (50, [('+', rect(0, -45, S, 45)), ('+', rect(0, -45, 50, -27)), ('+', rect(0, -9, 44, 9)),
               ('+', rect(0, 27, 50, 45))])
G['F'] = (50, [('+', rect(0, -45, S, 45)), ('+', rect(0, -45, 50, -27)), ('+', rect(0, -9, 44, 9))])
G['H'] = (56, [('+', rect(0, -45, S, 45)), ('+', rect(38, -45, 56, 45)), ('+', rect(0, -9, 56, 9))])
G['I'] = (38, [('+', rect(10, -45, 28, 45)), ('+', rect(0, -45, 38, -33)), ('+', rect(0, 33, 38, 45))])
G['K'] = (56, [('+', rect(0, -45, S, 45)), ('+', para(46, -45, 14, 9)), ('+', para(26, -9, 47, 45))])
G['L'] = (48, [('+', rect(0, -45, S, 45)), ('+', rect(0, 27, 48, 45))])
G['M'] = (74, [('+', rect(0, -45, S, 45)), ('+', rect(56, -45, 74, 45)), ('+', para(10, -45, 37, 12)),
               ('+', para(64, -45, 37, 12))])
G['N'] = (60, [('+', rect(0, -45, S, 45)), ('+', rect(42, -45, 60, 45)), ('+', para(10, -45, 50, 45))])
# S: an upper bowl open to the right (x 2..54) and a lower one open to the left (0..56), each drawn on its own and
# overlapping at the spine's middle (x 26..30), so the spine is one even 18-unit stroke with a round end at neither side;
# flat terminals as the 2's and the 5's
G['S'] = (56, [('|', [('+', rrect(2, -45, 54, 9, 27, 0, 0, 27)), ('-', rrect(2 + S, -27, 55, -9, 9, 0, 0, 9)),
                      ('-', rect(30, -10, 55, 10))]),
               ('|', [('+', rrect(0, -9, 56, 45, 0, 27, 27, 0)), ('-', rrect(-1, 9, 56 - S, 27, 0, 9, 9, 0)),
                      ('-', rect(-1, -10, 26, 10))])])
G['T'] = (56, [('+', rect(0, -45, 56, -27)), ('+', rect(19, -45, 37, 45))])
G['V'] = (60, [('+', poly((0, -45), (S, -45), (30, 17), (42, -45), (60, -45), (40, 45), (20, 45)))])
G['W'] = (82, [('+', rect(0, -45, S, 45)), ('+', rect(64, -45, 82, 45)), ('+', para(10, 45, 41, -12)),
               ('+', para(72, 45, 41, -12))])
G['X'] = (60, [('+', para(10, -45, 50, 45)), ('+', para(50, -45, 10, 45))])
G['Y'] = (60, [('+', para(10, -45, 30, 4)), ('+', para(50, -45, 30, 4)), ('+', rect(21, -4, 39, 45))])
G['Z'] = (54, [('+', rect(0, -45, 54, -27)), ('+', rect(0, 27, 54, 45)), ('+', para(44, -27, 10, 27))])
G['2'] = (56, [('+', rrect(0, -45, 56, 9, 0, 27, 27, 0)), ('-', rrect(-1, -27, 38, -9, 0, 9, 9, 0)),
               ('+', rect(0, -9, S, 45)), ('+', rect(0, 27, 56, 45))])
G['3'] = (56, [('+', rrect(2, -45, 54, 9, 0, 27, 27, 0)), ('+', rrect(0, -9, 56, 45, 0, 27, 27, 0)),
               ('-', rrect(-1, -27, 36, -9, 0, 9, 9, 0)), ('-', rrect(-1, 9, 38, 27, 0, 9, 9, 0))])
G['4'] = (56, [('+', rect(0, -45, S, 9)), ('+', rect(0, -9, 56, 9)), ('+', rect(36, -45, 54, 45))])
G['5'] = (56, [('+', rect(0, -45, 56, -27)), ('+', rect(0, -45, S, 9)),
               ('+', rrect(0, -9, 56, 45, 0, 27, 27, 0)), ('-', rrect(-1, 9, 38, 27, 0, 9, 9, 0))])
G['6'] = (58, [('+', rrect(0, -45, 58, 45, 25, 0, 25, 25)), ('-', rect(S, -27, 59, -9)),
               ('-', rrect(S, 9, 40, 27, 7, 7, 7, 7))])
G['7'] = (54, [('+', rect(0, -45, 54, -27)), ('+', para(45, -27, 20, 45))])
G['8'] = (58, [('+', rrect(3, -45, 55, 9, 27, 27, 27, 27)), ('+', rrect(0, -9, 58, 45, 27, 27, 27, 27)),
               ('-', rrect(21, -27, 37, -9, 8, 8, 8, 8)), ('-', rrect(S, 9, 40, 27, 9, 9, 9, 9))])
G['9'] = (58, [(op, [(58 - x, -y) for x, y in p]) for op, p in G['6'][1]])
G['!'] = (18, [('+', rect(0, -45, S, 17)), ('+', rect(0, 27, S, 45))])
G['.'] = (18, [('+', rect(0, 27, S, 45))])
G['?'] = (54, [('+', rrect(0, -45, 54, 9, 25, 25, 25, 0)), ('-', rrect(-1, -27, 36, -9, 0, 7, 7, 0)),
               ('-', rect(-1, -10, S, 10)), ('+', rect(S, -9, 36, 17)), ('+', rect(S, 27, 36, 45))])
G[' '] = (30, [])


def contours(c):
    w, ops = G[c]
    if not ops:
        return []
    pad = 4
    m = np.zeros(((90 + 2 * pad) * K, (w + 2 * pad) * K), np.uint8)
    def paint(m, ops):
        for op, p in ops:
            if op == '|':                                    # a part drawn on its own, then added
                part = np.zeros_like(m)
                paint(part, p)
                m |= part
                continue
            a = np.array([[(x + pad) * K * 16, (y + 45 + pad) * K * 16] for x, y in p], np.int32)
            cv2.fillPoly(m, [a], 255 if op == '+' else 0, lineType=cv2.LINE_8, shift=4)
    paint(m, ops)
    cs, _ = cv2.findContours(m, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    out = []
    for ct in cs:
        if cv2.contourArea(ct) < 4 * K * K:
            continue
        ap = cv2.approxPolyDP(ct, 0.35 * K, True)[:, 0, :]
        pts = [((x + 0.5) / K - pad, (y + 0.5) / K - 45 - pad) for x, y in ap]
        out.append([(min(255, max(0, round(2 * x))), max(-90, min(90, round(2 * y)))) for x, y in pts])
    out.sort(key=lambda q: (min(p[0] for p in q), min(p[1] for p in q)))
    return out


def header():
    rows, offs, data = [], [], []
    for c in CHARS:
        cs = contours(c)
        assert sum(len(q) + 1 for q in cs) <= 80, c                     # soon.c SN_GPMAX
        offs.append(len(data) // 2)
        for q in cs:
            data += [0, -128]                                            # a contour starts
            for x, y in q:
                data += [x, y]
        rows.append((c, G[c][0], len(cs), sum(len(q) for q in cs)))
    offs.append(len(data) // 2)
    lines = ['/* Generated by soon_font.py (the T2 demo\'s bold outline letters, screens/soon.c); do not edit. */',
             '/* sn_fchars order; ink widths in design units (cap height 90, y -45..45); contours as (x, y) in half',
             ' * design units, x from the ink box\'s left, each contour after a (0, -128) marker. */',
             f'static const uint8_t sn_fw[{len(CHARS)}] = {{ ' + ', '.join(str(G[c][0]) for c in CHARS) + ' };',
             f'static const uint16_t sn_fo[{len(CHARS) + 1}] = {{ ' + ', '.join(map(str, offs)) + ' };',
             f'static const int8_t sn_fp[{len(data)}] = {{']
    for i in range(0, len(data), 24):
        lines.append('    ' + ', '.join(str(v if j % 2 else (v if v < 128 else v - 256)) for j, v in
                                        enumerate(data[i:i + 24], start=0)) + ',')
    lines.append('};')
    return '\n'.join(lines) + '\n', rows, len(data)


def sheet(out):
    z = 3
    img = np.zeros((2 * 110 * z, 22 * 90 * z, 3), np.uint8)
    for i, c in enumerate(CHARS):
        ox, oy = (i % 21) * 92 * z + 8, (i // 21) * 110 * z + 60 * z
        for q in contours(c):
            p = np.array([[ox + x * z / 2, oy + y * z / 2] for x, y in q], np.int32)
            cv2.polylines(img, [p], True, (255, 255, 255), 1)
    cv2.imwrite(out, img)


if __name__ == '__main__':
    h, rows, n = header()
    here = Path(__file__).resolve().parent
    (here / 'soon_font.h').write_text(h)
    print(f'soon_font.h: {len(CHARS)} characters, {n // 2} points, {n + 2 * len(CHARS) + 2 * (len(CHARS) + 1)} B')
    if '--sheet' in sys.argv:
        sheet(sys.argv[sys.argv.index('--sheet') + 1])
