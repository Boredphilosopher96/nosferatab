"""Cuts Anton's letters into triangles for web/castle.js:   python3 site/glyphs.py > site/web/glyphs.js

Needs fonttools, brotli, mapbox_earcut and numpy."""
import json, mapbox_earcut, numpy
from fontTools.svgLib.path import parse_path
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont

font = TTFont('docs/assets/fonts/anton.woff2')
glyphs, names, scale = font.getGlyphSet(), font.getBestCmap(), 1000 / font['head'].unitsPerEm


def outline(glyph):
    pen, loops = DecomposingRecordingPen(glyphs), []
    glyph.draw(pen)
    for op, args in pen.value:
        if op == 'moveTo': loops.append([args[0]])
        elif op == 'lineTo': loops[-1].append(args[0])
        elif op == 'qCurveTo':
            points = list(args)
            while len(points) > 1:
                a, b = loops[-1][-1], points.pop(0)
                c = points[0] if len(points) == 1 else ((b[0] + points[0][0]) / 2, (b[1] + points[0][1]) / 2)
                for t in (1 / 3, 2 / 3, 1): loops[-1].append(tuple((1 - t) ** 2 * p + 2 * t * (1 - t) * q + t * t * r for p, q, r in zip(a, b, c)))
                if len(points) == 1: break
        elif op == 'curveTo': raise ValueError('cubic')
    cut = []
    for loop in loops:
        flat = []
        for x, y in loop:
            p = (round(x * scale), round(y * scale))
            if not flat or flat[-1] != p: flat.append(p)
        if flat[0] == flat[-1]: flat.pop()
        cut.append(flat)
    return cut


def area(loop): return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(loop, loop[1:] + loop[:1])) / 2


def inside(p, loop):
    odd = False
    for (ax, ay), (bx, by) in zip(loop, loop[1:] + loop[:1]):
        if (ay > p[1]) != (by > p[1]) and p[0] < (bx - ax) * (p[1] - ay) / (by - ay) + ax: odd = not odd
    return odd


out = {}
for ch in "Babcdefghijklmnopqrstuvwxyz0123456789.!?-'":
    glyph = glyphs[names[ord(ch)]]
    loops = outline(glyph)
    solid = max(loops, key=lambda l: abs(area(l)))
    turn = area(solid) > 0
    faces, points, ends = [], [], []
    for outer in (l for l in loops if (area(l) > 0) == turn):
        rings = [outer] + [l for l in loops if (area(l) > 0) != turn and inside(l[0], outer)]
        flat = [p for r in rings for p in r]
        tris = mapbox_earcut.triangulate_float64(numpy.array(flat, dtype=float), numpy.cumsum([len(r) for r in rings]))
        faces += [int(i) + len(points) for i in tris]
        ends += [len(points) + sum(len(q) for q in rings[:k + 1]) for k in range(len(rings))]
        points += flat
    out[ch] = [round(glyph.width * scale), [n for p in points for n in p], ends, faces, 1 if turn else -1]

# The vampire's head of docs/assets/logo.svg, with holes for its eyes, mouth and dots. Its y runs down.
def drawing(paths):
    pen = DecomposingRecordingPen({})
    for path in paths: parse_path(path, pen)
    loops = []
    for op, args in pen.value:
        if op == 'moveTo': loops.append([args[0]])
        elif op == 'lineTo': loops[-1].append(args[0])
        elif op in ('qCurveTo', 'curveTo'):
            a = loops[-1][-1]
            b, c, d = args if len(args) == 3 else ([a[k] + 2 / 3 * (args[0][k] - a[k]) for k in (0, 1)], [args[1][k] + 2 / 3 * (args[0][k] - args[1][k]) for k in (0, 1)], args[1])
            for i in range(1, 7):
                t = i / 6
                loops[-1].append(tuple(round((1 - t) ** 3 * a[k] + 3 * t * (1 - t) ** 2 * b[k] + 3 * t * t * (1 - t) * c[k] + t ** 3 * d[k], 1) for k in (0, 1)))
    return [l[:-1] if l[0] == l[-1] else l for l in loops]


HEAD = 'M34 96 6 0Q72 14 104 62H276Q308 14 374 0L346 96V320Q346 360 306 360H74Q34 360 34 320Z'
FACE = ['M86 166 172 200A44 44 0 0 1 86 196Z', 'M294 166 208 200A44 44 0 0 0 294 196Z', 'M104 264H276V282H258L236 340 214 282H166L144 340 122 282H104Z',
        *(f'M{x - 13} 105A13 13 0 1 0 {x + 13} 105A13 13 0 1 0 {x - 13} 105Z' for x in (78, 118, 158))]
rings = drawing([HEAD, *FACE])
rings = [r if (area(r) > 0) == (i == 0) else r[::-1] for i, r in enumerate(rings)]
flat, ends = [p for r in rings for p in r], [sum(len(r) for r in rings[:i + 1]) for i in range(len(rings))]
out['head'] = [380, [n for p in flat for n in p], ends, [int(i) for i in mapbox_earcut.triangulate_float64(numpy.array(flat, dtype=float), numpy.array(ends))], 1]
print('// Made by ../glyphs.py from Anton (SIL OFL): width, points, where each loop ends, triangles, which way loops turn.')
print('export const GLYPHS = ' + json.dumps(out, separators=(',', ':')))
