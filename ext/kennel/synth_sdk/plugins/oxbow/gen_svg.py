#!/usr/bin/env python3
"""Writes oxbow.svg and oxbow_geom.h, the Oxbow screen (direction H, owner 2026-11-15): a hand-placed geometric
front-facing Highland ox head between four corner arc gauges. No tracing: every stroke is placed here.

    python3 synth_sdk/plugins/oxbow/gen_svg.py [-o FILE]        (-o: the SVG only)

The spec is the owner's approved concept (OP1-Emulator docs/design/oxbow-v2/concepts/H-arcs-geo.png, spec.md
"2026-11-15: direction H"), minus its listed faults: one grey track per arc, fills equal to the values, about 40 head
strokes. The head is authored in the concept's pixels (left half, X <= 768) and mapped with one uniform scale K
(C(): the concept's arcs span y 140..845 there, which lands them on y 4.7..136.6, inside the OLED bottom margin);
the right half is the left one mirrored.

Pixel grid (as C64arp v8, kennel 0d5adf2c): the owner's 376 x 188 panels draw unit (x, y) at pixel (DEV_S x + 1/16,
DEV_S y), DEV_S = 1203/1024 = 1.1748. Static vertices sit on pixel centres; the mirror is taken in pixel space
(column i <-> 375 - i), so the two halves render pixel for pixel alike; points on the axis sit on the pixel edge
between columns 187 and 188. Lines are one pixel (W = 0.85 units). The default 400 x 200 panel (1.25) is off this
grid and renders a little softer.

Only line, circle, path (M/L/Z, one subpath), polyline and g; at most two decimals per number. Output passes
through display/compact_svg.py.

Moving parts (ids oxbow.c's screen code looks up; their numbers go to oxbow_geom.h):
  hornl, hornr      the blue horns (TONE): stretched out from their roots (HORN_PIVOT), drooping below the default
  birdl, birdr      the red birds (WARMTH): walk out along their horn's top edge (OX_BIRD_* under the feet)
  bell              the green bell (SHAPE, RES): swings about its ring
  breathl, breathr  the white breath clouds (CONTOUR, the filter envelope): each scales from its muzzle corner
  s0..s5            the six voice stars, lit per playing voice (a dim copy under each)
  bar0..3           iter's hidden bars (the firmware's own screen code looks them up)
The four arc tracks and SHAPE's six notches are static here; oxbow.c draws the coloured fills (OX_ARC, the
top-left track's points, mirrored to the other three corners) and the corner text.
Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
"""
import argparse
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'display'))
from compact_svg import compact_svg            # noqa: E402
from svgart import shape                       # noqa: E402

BLUE, GREEN, WHITE, RED = '#698EFF', '#00ED95', '#FFFFFF', '#FF3A5D'
YELLOW, LAV, LAV_DIM, GREY, BLACK = '#F2C14E', '#DED7FF', '#3C384F', '#55555F', '#010101'
W = 0.85                                       # one pixel on the 376 panels
DEV_S, DEV_X0 = 1203 / 1024, 1 / 16
K = 0.1887                                     # concept px -> units
CX0, CY0 = 768, 140                            # concept point that lands on (160, Y_TOP)
HEAD_DY = 6 / DEV_S                            # direction H fix 2 (owner 2026-11-15): the head 6 px lower, the bell
Y_TOP = 4.68 + HEAD_DY                          # at the y 138 margin; the arcs and the corner text stay where they were


# ---- the grid ----

def px_x(u):
    return DEV_S * u + DEV_X0


def gx(i):
    """unit x of pixel column i's centre"""
    return (i + .5 - DEV_X0) / DEV_S


def gy(j):
    return (j + .5) / DEV_S


AXIS = (188 - DEV_X0) / DEV_S                   # the pixel edge between columns 187 and 188: the mirror axis
MX = (376 - 2 * DEV_X0) / DEV_S                 # x' = MX - x mirrors pixel centres onto pixel centres
MY = 166 / DEV_S                                # y' = MY - y: rows j <-> 165 - j (the arcs' top / bottom halves)


def snap(p):
    x, y = p
    x = AXIS if abs(x - AXIS) < .3 else gx(math.floor(px_x(x)))
    return (x, gy(math.floor(DEV_S * y)))


def C(X, Y):
    """concept px -> units"""
    return (160 + (X - CX0) * K, Y_TOP + (Y - CY0) * K)


def cs(pts):
    return [snap(C(*p)) for p in pts]


def mirror(pts):
    return [(MX - x, y) for x, y in pts]


def sym(pts):
    """a left-half run that ends on the axis, continued with its mirror image back out"""
    m = mirror(pts[::-1])
    return pts + (m[1:] if abs(pts[-1][0] - AXIS) < 1e-6 else m)


def line(pts, color=YELLOW, w=W, closed=False, fill='none'):
    return shape(pts, color, w, closed, fill)


def pair(pts, color=YELLOW, w=W, closed=False):
    """a left-half stroke and its mirror"""
    return [line(pts, color, w, closed), line(mirror(pts), color, w, closed)]


def circle(c, r, color, w=W, fill='none'):
    f = lambda v: f'{v:.2f}'.rstrip('0').rstrip('.')
    return f'<circle cx="{f(c[0])}" cy="{f(c[1])}" r="{f(r)}" fill="{fill}" stroke="{color}" stroke-width="{f(w)}"/>'


# ---- the head (concept px, left half) ----

OUTLINE = [(591, 442), (662, 369), (717, 342), (768, 342)]           # cheek top, crown edge, the flat poll
CROWN = [(745, 342), (657, 447), (662, 369)]                          # the forehead plane under the crown edge
EAR = [(588, 462), (552, 461), (508, 485), (526, 516), (580, 542), (596, 542)]
EAR_IN = [(508, 485), (568, 482)]
TUFT = [(582, 476), (607, 462), (620, 445)]
FRINGE = [(639, 452), (639, 512), (672, 467), (681, 545), (715, 470), (736, 545), (768, 465)]   # the W, to the axis
STRANDS = [[(742, 372), (717, 457)],                                  # from the crown
           [(602, 487), (602, 567)],                                  # cheek edge
           [(625, 545), (632, 585), (642, 560), (655, 597)],          # cheek zigzags
           [(637, 600), (642, 625), (649, 610), (660, 640)],
           [(692, 549), (702, 587)],                                  # over the muzzle
           [(731, 562), (723, 587)],
           [(682, 668), (699, 706), (707, 690), (722, 740)]]          # beard beside the bell
MUZZLE = [(768, 594), (722, 594), (698, 617), (698, 647), (722, 666), (768, 666)]
NOSTRIL = (735, 646)                            # centre of the left nostril: a small upright oval, low in the muzzle,
NOSTRIL_R = (1.25, 2.0)                         # its top leaning out (no '> <' eyes)
NOSTRIL_TILT = -14                              # degrees
# the left horn (closed): root on the crown edge, top edge out to the tip, bottom edge back to the ear
HORN = [(640, 392), (545, 398), (480, 388), (405, 368), (335, 330), (365, 362), (422, 405), (480, 436), (586, 452)]
FACETS = [[(545, 398), (575, 449)], [(480, 388), (505, 441)], [(405, 368), (430, 413)]]
HORN_TOP = HORN[:5]                             # root .. tip: the birds' walk
HORN_PIVOT = (618, 420)                         # under the fur: the horn stretches from here
BIRD_AT = 70                                    # concept px from the tip along the top edge: the feet at WARMTH max
BIRD_WALK = 145                                 # concept px further in at WARMTH 0
BIRD_N = 13
# the left bird (faces the head, feet at the origin, units)
BIRD = [(-7.2, -3.6), (-2.6, -3.2), (0.6, -6.0), (2.4, -7.6), (4.2, -7.6), (5.4, -6.7), (7.4, -6.4), (5.4, -5.8),
        (5.0, -4.2), (3.2, -2.0), (-0.6, -1.6), (-3.8, -2.2)]
BIRD_WING = [(-3.4, -3.0), (0.2, -4.2), (2.4, -3.4)]
BIRD_LEG = [(0.4, -1.7), (0.4, 0)]
BIRD_EYE = (3.9, -6.5)
# stars: six four-point sparkles above the head (centres, units; the outer pair lowest)
STARS = [(121, 31 + HEAD_DY), (135, 22 + HEAD_DY), (149, 15 + HEAD_DY)]
STAR_R, STAR_WAIST = 3.4, 0.85


def star(c):
    pts = []
    for i in range(8):
        a = math.pi / 4 * i
        r = STAR_R if i % 2 == 0 else STAR_WAIST
        pts.append((c[0] + r * math.sin(a), c[1] - r * math.cos(a)))
    return pts


# ---- the bell (concept px; pivot at the ring) ----

RING, RING_R = (768, 700), 1.9
BELL_BODY = [(750, 712), (787, 712), (808, 777), (728, 777)]
BELL_LIP = [(722, 781), (726, 790), (810, 790), (814, 781)]
CLAPPER, CLAPPER_R = (768, 802), 1.6
HANGER = [(744, 676), (757, 694)]


# ---- the breath (units, left cloud; pivot at the muzzle corner) ----

def cloud(cx, cy):
    """a round puff: the outline of six lobes (centre offsets and radii, units), walked clockwise, one closed path"""
    lobes = [(-9.6, 1.2, 3.6), (-5.0, -3.2, 4.6), (2.6, -3.6, 4.4), (9.0, 0.0, 3.6), (3.8, 3.6, 3.4), (-3.6, 3.8, 3.4)]
    lobes = [(cx + dx, cy + dy, r) for dx, dy, r in lobes]

    def meet(a, b):
        """the outer crossing of circles a and b"""
        (x0, y0, r0), (x1, y1, r1) = a, b
        d = math.hypot(x1 - x0, y1 - y0)
        l = (r0 * r0 - r1 * r1 + d * d) / (2 * d)
        h = math.sqrt(max(0.0, r0 * r0 - l * l))
        mx, my = x0 + l * (x1 - x0) / d, y0 + l * (y1 - y0) / d
        p = [(mx + h * (y1 - y0) / d, my - h * (x1 - x0) / d), (mx - h * (y1 - y0) / d, my + h * (x1 - x0) / d)]
        return max(p, key=lambda q: math.hypot(q[0] - cx, q[1] - cy))
    n = len(lobes)
    pts = []
    for i, c in enumerate(lobes):
        p0, p1 = meet(lobes[i - 1], c), meet(c, lobes[(i + 1) % n])
        a0 = math.atan2(p0[1] - c[1], p0[0] - c[0])
        a1 = math.atan2(p1[1] - c[1], p1[0] - c[0])
        while a1 <= a0:
            a1 += 2 * math.pi
        m = max(2, round((a1 - a0) / math.radians(30)))
        pts += [(c[0] + c[2] * math.cos(a0 + (a1 - a0) * k / m), c[1] + c[2] * math.sin(a0 + (a1 - a0) * k / m))
                for k in range(m)]
    return pts


# ---- the arcs ----

ARC_TOP = (127, 5)                              # pixel (column, row) of the top-left arc's top end
ARC_RPX = 49                                    # radius in pixels
ARC_SEG = 18                                    # segments (5 degrees each)
NOTCH_IN = (1.4, 3.6)                           # SHAPE's notches: from R - a to R - b, inward


def arc_pts():
    cxp, cyp = ARC_TOP[0] + .5, ARC_TOP[1] + .5 + ARC_RPX     # centre, pixel coordinates
    out = []
    for i in range(ARC_SEG + 1):
        a = math.radians(90 + 90 * i / ARC_SEG)
        X, Y = cxp + ARC_RPX * math.cos(a), cyp - ARC_RPX * math.sin(a)
        out.append(((X - DEV_X0) / DEV_S, Y / DEV_S))
    return out, ((cxp - DEV_X0) / DEV_S, cyp / DEV_S), ARC_RPX / DEV_S


def corners(pts):
    """top-left, top-right, bottom-left, bottom-right copies"""
    return [pts, mirror(pts), [(x, MY - y) for x, y in pts], [(MX - x, MY - y) for x, y in pts]]


def walk(path, start, length, n):
    """n points along polyline `path` from distance start over length (tip -> root)"""
    seg = [(math.dist(a, b), a, b) for a, b in zip(path, path[1:])]

    def at(d):
        for L, a, b in seg:
            if d <= L:
                t = d / L
                return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
            d -= L
        return path[-1]
    return [at(start + length * k / (n - 1)) for k in range(n)]


def svg():
    out = ['<svg version="1.1" id="Layer_1" xmlns="http://www.w3.org/2000/svg" x="0px" y="0px" width="320px" '
           'height="160px" viewBox="0 0 320 160">']
    G = {}
    # arcs: grey tracks, SHAPE's notches (top right, at the zone centres)
    arc, centre, R = arc_pts()
    for a in corners(arc):
        out.append(line(a, GREY))
    rc = (MX - centre[0], centre[1])
    for z in range(6):
        t = math.radians(90 - 90 * (z + .5) / 6)
        u = (math.cos(t), -math.sin(t))
        out.append(line([(rc[0] + (R - NOTCH_IN[0]) * u[0], rc[1] + (R - NOTCH_IN[0]) * u[1]),
                         (rc[0] + (R - NOTCH_IN[1]) * u[0], rc[1] + (R - NOTCH_IN[1]) * u[1])], GREY))
    # stars: dim copies, then the lit ones
    stars = [snap(c) for c in STARS]
    stars += mirror(stars[::-1])
    for c in stars:
        out.append(line(star(c), LAV_DIM, .3, True, LAV_DIM))
    for i, c in enumerate(stars):
        out.append(f'<g id="s{i}">' + line(star(c), LAV, .3, True, LAV) + '</g>')
    # horns (behind the head's lines)
    horn = cs(HORN)
    facets = [cs(f) for f in FACETS]
    for s, mir in (('l', lambda p: p), ('r', mirror)):
        out.append(f'<g id="horn{s}">' + line(mir(horn), BLUE, closed=False)
                   + ''.join(line(mir(f), BLUE) for f in facets) + '</g>')
    # the head
    out.append(line(sym(cs(OUTLINE))))
    out += pair(cs(CROWN))
    out += pair(cs(EAR))
    out += pair(cs(EAR_IN))
    out += pair(cs(TUFT))
    out.append(line(sym(cs(FRINGE))))
    for st in STRANDS:
        out += pair(cs(st))
    out.append(line(sym(cs(MUZZLE)), WHITE, closed=True))
    nc = snap(C(*NOSTRIL))
    t = math.radians(NOSTRIL_TILT)
    oval = [(NOSTRIL_R[0] * math.cos(a), NOSTRIL_R[1] * math.sin(a)) for a in (math.pi * k / 5 for k in range(10))]
    out += pair([(nc[0] + x * math.cos(t) - y * math.sin(t), nc[1] + x * math.sin(t) + y * math.cos(t)) for x, y in oval],
                WHITE, closed=True)
    # birds
    top = cs(HORN_TOP)[::-1]                     # tip -> root
    feet = walk(top, BIRD_AT * K, 0, 2)[0]
    path = walk(top, (BIRD_AT + BIRD_WALK) * K, -BIRD_WALK * K, BIRD_N)   # WARMTH 0 .. max
    for s, sg in (('l', 1), ('r', -1)):
        fx, fy = feet if sg > 0 else (MX - feet[0], feet[1])
        tr = lambda pts: [(fx + sg * x, fy + y) for x, y in pts]
        eye = (fx + sg * BIRD_EYE[0], fy + BIRD_EYE[1])
        out.append(f'<g id="bird{s}">' + line(tr(BIRD), RED, closed=True) + line(tr(BIRD_WING), RED)
                   + line(tr(BIRD_LEG), RED) + circle(eye, .45, RED, .3, RED) + '</g>')
        G[f'feet_{s}'] = (fx, fy)
        G[f'path_{s}'] = [(sg * (x - feet[0]), y - feet[1]) for x, y in path]
    # bell
    ring = C(*RING)
    ring = (AXIS, gy(math.floor(DEV_S * ring[1])))
    body = cs(BELL_BODY)
    body = [(AXIS - abs(AXIS - x) if i in (0, 3) else AXIS + abs(AXIS - x), y) for i, (x, y) in enumerate(body)]
    lip = cs(BELL_LIP)
    lip = [(AXIS - abs(AXIS - x) if i < 2 else AXIS + abs(AXIS - x), y) for i, (x, y) in enumerate(lip)]
    clap = (AXIS, C(*CLAPPER)[1])
    hang = cs(HANGER)
    out.append('<g id="bell">' + line(hang, GREEN) + line(mirror(hang), GREEN) + circle(ring, RING_R, GREEN)
               + line(body, GREEN, closed=True) + line(lip, GREEN) + circle(clap, CLAPPER_R, GREEN) + '</g>')
    G['bell'] = ring
    # breath: a short puff line from the muzzle corner and a small cloud, each side
    corner = snap(C(698, 632))
    corner = (corner[0] - .6, corner[1])
    puff = [corner, (corner[0] - 3.5, corner[1] + .6), (corner[0] - 7, corner[1] + 1.8)]
    cl = cloud(corner[0] - 19.5, corner[1] + 3.2)
    for s, mir in (('l', lambda p: p), ('r', mirror)):
        out.append(f'<g id="breath{s}">' + line(mir(puff), WHITE) + line(mir(cl), WHITE, closed=True) + '</g>')
        G[f'breath_{s}'] = mir([corner])[0]
    out += [f'<line id="bar{i}" x1="{1.5 + 2 * i}" y1="2" x2="{1.5 + 2 * i}" y2="1" stroke="{BLACK}" stroke-width="1"/>'
            for i in range(4)]
    out.append('</svg>')
    G['arc'] = arc
    G['horn_l'] = snap(C(*HORN_PIVOT))
    G['horn_r'] = mirror([G['horn_l']])[0]
    return compact_svg('\n'.join(out) + '\n'), G


def geom(G):
    q = lambda v: round(v * 1024)
    g = ['/* generated by gen_svg.py: oxbow.svg geometry for the screen code, Q10 screen units */']
    for s in 'lr':
        x, y = G[f'horn_{s}']
        g.append(f'#define OX_HORN_{s.upper()}_X {q(x)}\n#define OX_HORN_{s.upper()}_Y {q(y)}')
    g.append(f'#define OX_BELL_X {q(G["bell"][0])}\n#define OX_BELL_Y {q(G["bell"][1])}')
    for s in 'lr':
        x, y = G[f'breath_{s}']
        g.append(f'#define OX_BREATH_{s.upper()}_X {q(x)}\n#define OX_BREATH_{s.upper()}_Y {q(y)}')
    g.append(f'#define OX_BIRD_N {BIRD_N}            /* bird path points under the feet, WARMTH 0 .. max; the last is the SVG pose */')
    for s in 'lr':
        fx, fy = G[f'feet_{s}']
        g.append(f'#define OX_FEET_{s.upper()}_X {q(fx)}\n#define OX_FEET_{s.upper()}_Y {q(fy)}')
        pts = ', '.join(f'{{{q(dx)}, {q(dy)}}}' for dx, dy in G[f'path_{s}'])
        g.append(f'static const int32_t OX_BIRD_{s.upper()}[OX_BIRD_N][2] = {{ {pts} }};')
    g.append(f'#define OX_ARC_N {len(G["arc"])}             /* the top-left track, top end -> side end; x\' = OX_ARC_MX - x, y\' = OX_ARC_MY - y mirror it */')
    g.append(f'#define OX_ARC_MX {q(MX)}\n#define OX_ARC_MY {q(MY)}')
    pts = ', '.join(f'{{{q(x)}, {q(y)}}}' for x, y in G['arc'])
    g.append(f'static const int32_t OX_ARC[OX_ARC_N][2] = {{ {pts} }};')
    return '\n'.join(g) + '\n'


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-o', '--output', type=Path)
    a = ap.parse_args()
    out = a.output or HERE / 'oxbow.svg'
    text, G = svg()
    out.write_text(text)
    if a.output is None:
        (HERE / 'oxbow_geom.h').write_text(geom(G))
    n = sum(text.count(t) for t in ('<polyline', '<line', '<path', '<circle'))
    print(f'{out}: {out.stat().st_size} bytes, {n} elements')
