"""The ground and walls drawn whole (07.12.2026): a battle stage's surfaces, each laid out as it lies, from the pack's
pictures, as pictures whose seams are blended away - the pack's tiles were drawn each on its own, so where two meet
their drawings do not continue; on one picture of the whole surface they can.

From dumps of the bridge (XENO_GROUND_DUMP: ground.jsonl, the pages' pictures; a part found in several, the dump with
the most of its polygons): each model part's polygons split into charts - joined by shared edges, facing the same way
(the largest axis of the normal, with its sign) - each chart laid onto the plane across that axis (a floor's x and z, a
wall's other two), its polygons drawn through their texels (a quad as the GPU's two triangles), each one continued past
its edges by its own texels mirrored within its tile (its quad's texel rectangle, so no neighbour of the atlas comes
in), and the lot blended by a Laplacian pyramid (LEVELS levels: the tone over a wide band, the detail over a narrow one),
as a panorama's pictures are. A chart of fewer than MIN_POLYGONS polygons has no seam inside to take away: left out.

Writes the charts on sheets, <out>/sheet_<N>.png (at most SHEET a side; a larger chart alone on its own), and
<out>/index.txt, a line per chart (its picture is its sheet; u0, v0, width and height are the sheet's, so the chart's
place on it needs no field of its own):
"<shape> <slot> <bone> <picture> <axis u> <axis v> <u0> <v0> <pixels per unit> <width> <height> <numbers,...>
<pages,...> <which,...>": a corner's place in the picture is ((its coordinate on axis u) - u0) * pixels per unit,
likewise v; pages are the keys ("view-state") of the pages the chart's polygons sampled, which gives each number's
page among them - the bridge draws a polygon from the chart only while its page is in that state (another palette, a
texture an event swapped: its tiles as before).

A field map's dump (slot -1: the bridge's FieldGroundSlot) is built the same way.

Cut-outs (08.12.2026): a polygon whose own texels (its texel rectangle through its CLUT) hold a transparent texel -
leaves, fences, grates - is left out of the dump by the bridge (TexelsCutOut), and the bridge never draws one from a
chart; dumps made before that hold them, and charts sewn from those blended their neighbours toward the holes' black.
Such a dump's cut-outs are left out here by the same rule (cut_out: a texel of the polygon's texel rectangle whose
picture's pixels are mostly transparent); --keep-cut-outs sews them as before.

  python tools/ground_whole.py --dumps <dump folder> --out ground
"""
import argparse
import collections
import json
import os

import cv2
import numpy as np
from PIL import Image

LEVELS = 6
# For checks: a path to write the last built chart's tiles as they are now (no blending) to.
HARD = os.environ.get('GROUND_HARD', '')
COUNT = [0]
APRON = 2 ** (LEVELS + 1)
MIN_POLYGONS = 4
# Polygons of one chart that overlap in its plane are sewn on separate charts (unoverlapped): rasterised OVERLAP_SIDE
# pixels across the chart, a polygon may cover at most OVERLAP of its own inner area already taken.
OVERLAP_SIDE = 512
OVERLAP = 0.02
MARGIN = 8
# Made boundaries (08.12.2026): two polygons of a chart that share an edge are told apart by what each shows near it -
# its own picture low-passed (EDGE_SIGMA texels), EDGE_SAMPLES points along the edge, EDGE_INSET texels inside each - as
# the mean absolute difference of R, G, B (0-255). Up to EDGE_LIMIT: a seam of the upscale, blended as before; above it:
# a made boundary (wood against stone), not blended across - the chart's polygons are blended in groups joined through
# their alike edges only, each group continued by its own polygons, the groups' borders kept as the polygons' edges.
# None: every edge blended (the old way).
EDGE_SIGMA = 1.5
EDGE_SAMPLES = 8
EDGE_INSET = 2.0
# 24 from the measure (out/world_ground/edges, 08.12.2026): natural ground (field maps 15, 22) has 0.3 % of its edges
# above it, the built maps (1, 13, 6) 14.8 %; no clean gap - natural cliff seams reach 30-45, a moss-top against planks
# stays at 17. The well's lid in Lahan (about 60) is cut; battle stage 1 is unchanged.
EDGE_LIMIT = 24.0
# For the measure: a file to append every edge's difference to (map, shape, polygons, difference, the sides' pages).
EDGE_LOG = os.environ.get('GROUND_EDGES', '')
# For checks: GROUND_EDGE_SHOW=<path.png>: each chart's tiles as they are (unblended) with its edges drawn over them by
# their difference (green up to 8, yellow to 16, orange to 32, red past), <path>_<n>.png.
EDGE_SHOW = os.environ.get('GROUND_EDGE_SHOW', '')
EDGES_SEEN = []
# For the measure: GROUND_EDGES_ONLY=1 measures the edges and builds nothing.
EDGES_ONLY = os.environ.get('GROUND_EDGES_ONLY', '') == '1'
EDGE_SIGMA = float(os.environ.get('GROUND_EDGE_SIGMA', EDGE_SIGMA))
EDGE_INSET = float(os.environ.get('GROUND_EDGE_INSET', EDGE_INSET))
SHEET = 2048
# The plane a chart is laid on, by the axis its polygons face: (axis u, axis v).
PLANES = {0: (2, 1), 1: (0, 2), 2: (0, 1)}


def page_image(dump, key, cache):
    if (dump, key) not in cache:
        name = key.replace(':', '_')
        path = next(os.path.join(dump, f) for f in os.listdir(dump) if f.startswith(name + '_') and f.endswith('.rgba'))
        side = int(path.rsplit('_', 1)[1].split('.')[0])
        cache[(dump, key)] = np.fromfile(path, np.uint8).reshape(side, side, 4)[..., :3].astype(np.float32)
    return cache[(dump, key)]


def cut_out(dump, polygon, cache):
    """Whether a polygon is a cut-out (the bridge's TexelsCutOut, read from the dump's page picture): a texel of its texel
    rectangle whose pixels (side / 256 a texel each way) are mostly transparent."""
    key = ('alpha', dump, polygon['page'])
    if key not in cache:
        name = polygon['page'].replace(':', '_')
        path = next(os.path.join(dump, f) for f in os.listdir(dump) if f.startswith(name + '_') and f.endswith('.rgba'))
        side = int(path.rsplit('_', 1)[1].split('.')[0])
        alpha = np.fromfile(path, np.uint8).reshape(side, side, 4)[..., 3]
        per = side // 256
        cache[key] = alpha.reshape(256, per, 256, per).mean(axis=(1, 3)) < 128
    holes = cache[key]
    us = [c[3] for c in polygon['corners']]
    vs = [c[4] for c in polygon['corners']]
    u0, u1 = max(min(us), 0), min(max(us), 255)
    v0, v1 = max(min(vs), 0), min(max(vs), 255)
    return bool(holes[v0:v1 + 1, u0:u1 + 1].any())


def triangles(polygon):
    corners = polygon['corners']
    return [corners[:3]] if len(corners) == 3 else [[corners[0], corners[1], corners[2]], [corners[1], corners[3], corners[2]]]


def facing(polygon):
    """The axis its normal lies along most, and the sign: 0..5, or None for a degenerate one."""
    c = np.array([q[:3] for q in polygon['corners'][:3]], float)
    n = np.cross(c[1] - c[0], c[2] - c[0])
    if np.linalg.norm(n) < 1e-6:
        return None
    axis = int(np.argmax(np.abs(n)))
    return axis * 2 + (1 if n[axis] > 0 else 0)


def charts(polygons):
    """The part's polygons split into charts: same facing, joined through shared edges."""
    parent = list(range(len(polygons)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    faces = [facing(p) for p in polygons]
    edges = {}
    for i, p in enumerate(polygons):
        if faces[i] is None:
            continue
        for tri in triangles(p):
            for a in range(3):
                key = tuple(sorted((tuple(tri[a][:3]), tuple(tri[(a + 1) % 3][:3]))))
                other = edges.setdefault((faces[i], key), i)
                if other != i:
                    parent[find(i)] = find(other)
    groups = collections.defaultdict(list)
    for i, p in enumerate(polygons):
        if faces[i] is not None:
            groups[find(i)].append(p)
    out = []
    for members in groups.values():
        face = facing(members[0])
        out += [(face, layer) for layer in unoverlapped(members, *PLANES[face // 2])]
    return out


def unoverlapped(members, au, av):
    """A chart's polygons in layers that do not overlap in the chart's plane (08.12.2026: the black plank wall by Lahan's
    door - the doorway's dark inside lies on the wall's plane a step behind it, joined to it through the jamb; sewn on
    one picture, the later polygon painted over the earlier, and the wall showed the doorway's black). Each polygon goes
    to the first layer it overlaps by at most OVERLAP of its own area (shared edges aside), else to a new layer."""
    pts = [np.array([[q[au], q[av]] for q in p['corners']], float) for p in members]
    low = np.min([a.min(axis=0) for a in pts], axis=0)
    high = np.max([a.max(axis=0) for a in pts], axis=0)
    scale = OVERLAP_SIDE / max(float((high - low).max()), 1.0)
    shape = (int((high[1] - low[1]) * scale) + 3, int((high[0] - low[0]) * scale) + 3)
    layers = []
    for p, a in zip(members, pts):
        mask = np.zeros(shape, np.uint8)
        corners = (a - low) * scale + 1
        for tri in [corners[:3]] + ([corners[[1, 3, 2]]] if len(corners) == 4 else []):
            cv2.fillConvexPoly(mask, np.round(tri * 16).astype(np.int32), 1, shift=4)
        inner = cv2.erode(mask, np.ones((3, 3), np.uint8))
        area = max(int(inner.sum()), 1)
        for layer in layers:
            if int((layer[0] & inner).sum()) <= OVERLAP * area:
                layer[0] |= mask
                layer[1].append(p)
                break
        else:
            layers.append([mask.copy(), [p]])
    return [members for _, members in layers]


def sample(page, scale, rect, uv):
    """The page's picture at texel coordinates uv (h x w x 2), mirrored into rect (u0, v0, u1, v1) beyond it."""
    u0, v0, u1, v1 = rect

    def mirror(t, lo, hi):
        span = max(hi - lo, 1e-3)
        t = np.mod(t - lo, 2 * span)
        return lo + np.where(t > span, 2 * span - t, t)

    u = mirror(uv[..., 0], u0, u1) * scale - 0.5
    v = mirror(uv[..., 1], v0, v1) * scale - 0.5
    return cv2.remap(page, u.astype(np.float32), v.astype(np.float32), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REFLECT)


def blurred_page(dump, key, cache):
    """A page's picture low-passed over EDGE_SIGMA texels (for the edges' measure)."""
    if ('blur', dump, key) not in cache:
        page = page_image(dump, key, cache)
        sigma = EDGE_SIGMA * page.shape[0] / 256
        cache[('blur', dump, key)] = cv2.GaussianBlur(page, (0, 0), sigma, borderType=cv2.BORDER_REFLECT)
    return cache[('blur', dump, key)]


def edge_side(polygon, a, b, blurred, scale):
    """What a polygon shows along its edge from corner a to corner b (indices), EDGE_INSET texels inside it: EDGE_SAMPLES colours."""
    corners = polygon['corners']
    tri = next(t for t in triangles(polygon) if corners[a] in t and corners[b] in t)
    third = next(q for q in tri if q is not corners[a] and q is not corners[b])
    ta, tb, tc = (np.array([q[3], q[4]], float) + 0.5 for q in (corners[a], corners[b], third))
    tus = [q[3] for q in corners]
    tvs = [q[4] for q in corners]
    rect = (min(tus), min(tvs), max(tus) + 1, max(tvs) + 1)
    t = (np.arange(EDGE_SAMPLES) + 0.5) / EDGE_SAMPLES
    along = ta[None, :] + (tb - ta)[None, :] * t[:, None]
    # Inward: toward the triangle's third corner, EDGE_INSET texels (at most half the way).
    toward = tc[None, :] - along
    length = np.maximum(np.linalg.norm(toward, axis=1, keepdims=True), 1e-6)
    inside = along + toward / length * np.minimum(EDGE_INSET, length / 2)
    return sample(blurred, scale, rect, inside[None, :, :].astype(np.float32))[0]


def edge_groups(polygons, dump, cache, label=''):
    """The chart's polygons in blend groups: joined through edges whose sides are alike (EDGE_LIMIT); a list of lists
    of indices. With EDGE_LIMIT None, one group. Every edge's difference appended to EDGE_LOG when it is set."""
    if EDGE_LIMIT is None and not EDGE_LOG and not EDGE_SHOW:
        return [list(range(len(polygons)))]
    parent = list(range(len(polygons)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    seen = {}
    lines = []
    for i, p in enumerate(polygons):
        for tri in triangles(p):
            for k in range(3):
                qa, qb = tri[k], tri[(k + 1) % 3]
                key = tuple(sorted((tuple(qa[:3]), tuple(qb[:3]))))
                a, b = p['corners'].index(qa), p['corners'].index(qb)
                if key not in seen:
                    seen[key] = (i, a, b)
                    continue
                j, ja, jb = seen[key]
                if j == i:
                    continue
                pj = polygons[j]
                # The same two places: the other polygon's corners in the same order as this one's.
                if tuple(pj['corners'][ja][:3]) != tuple(qa[:3]):
                    ja, jb = jb, ja
                bi = blurred_page(dump, p['page'], cache)
                bj = blurred_page(dump, pj['page'], cache)
                ci = edge_side(p, a, b, bi, bi.shape[0] / 256)
                cj = edge_side(pj, ja, jb, bj, bj.shape[0] / 256)
                difference = float(np.abs(ci - cj).mean())
                EDGES_SEEN.append((qa, qb, difference))
                if EDGE_LOG:
                    lines.append(f"{label},{p['shape']},{p['number']},{pj['number']},{difference:.2f},{p['page']},{pj['page']}\n")
                if EDGE_LIMIT is None or difference <= EDGE_LIMIT:
                    parent[find(i)] = find(j)
    if lines:
        with open(EDGE_LOG, 'a', encoding='ascii') as file:
            file.writelines(lines)
    if EDGE_LIMIT is None:
        return [list(range(len(polygons)))]
    groups = collections.defaultdict(list)
    for i in range(len(polygons)):
        groups[find(i)].append(i)
    return list(groups.values())


def gaussian_pyramid(image, levels):
    out = [image]
    for _ in range(levels):
        out.append(cv2.pyrDown(out[-1]))
    return out


def laplacian_pyramid(image, levels):
    gauss = gaussian_pyramid(image, levels)
    out = [gauss[k] - cv2.pyrUp(gauss[k + 1], dstsize=(gauss[k].shape[1], gauss[k].shape[0])) for k in range(levels)]
    return out + [gauss[-1]]


def build(polygons, dump, cache, au, av, label=''):
    """One chart's picture: (picture, u0, v0, pixels per unit, numbers), or None."""
    ratios = []
    for p in polygons:
        scale = page_image(dump, p['page'], cache).shape[0] / 256
        c = p['corners']
        for a, b in ((0, 1), (0, 2)):
            du = np.hypot(c[b][3] - c[a][3], c[b][4] - c[a][4])
            dx = np.hypot(c[b][au] - c[a][au], c[b][av] - c[a][av])
            if dx > 1:
                ratios.append(du * scale / dx)
    if not ratios:
        return None
    density = float(np.median(ratios))
    if density < 1e-3:
        return None   # its polygons each sample one texel (a flat colour): nothing to sew
    us =[q[au] for p in polygons for q in p['corners']]
    vs = [q[av] for p in polygons for q in p['corners']]
    u0, v0 = min(us) - APRON / density, min(vs) - APRON / density
    step = 2 ** LEVELS
    width = int(np.ceil(((max(us) - u0) * density + APRON) / step)) * step
    height = int(np.ceil(((max(vs) - v0) * density + APRON) / step)) * step
    if width * height > 8192 * 8192:
        return None
    shapes = [(height >> k, width >> k) for k in range(LEVELS + 1)]
    hard = np.zeros((height, width, 3), np.float32) if HARD else None
    EDGES_SEEN.clear()
    groups = edge_groups(polygons, dump, cache, label)
    if EDGES_ONLY:
        return None
    composed = np.zeros((height, width, 3), np.float32)
    covered = np.zeros((height, width), bool)
    best = np.full((height, width), -1.0, np.float32)
    for group in groups:
        out, cover, weight = blend_group([polygons[i] for i in group], dump, cache, au, av, u0, v0, density, width, height, shapes, step, hard)
        # Inside a group's polygons: its blend; elsewhere (the apron): the group weighing most there.
        take = cover | (~covered & (weight > best))
        composed[take] = out[take]
        best = np.where(take, np.maximum(weight, best), best)
        covered |= cover
    out = composed
    if hard is not None:
        COUNT[0] += 1
        Image.fromarray(np.clip(hard, 0, 255).astype(np.uint8)).save(HARD.replace('.png', f'_{COUNT[0]}.png'))
        if EDGE_SHOW:
            shown = np.clip(hard, 0, 255).astype(np.uint8)
            for qa, qb, difference in EDGES_SEEN:
                colour = (0, 255, 0) if difference <= 8 else (255, 255, 0) if difference <= 16 else (255, 128, 0) if difference <= 32 else (255, 0, 0)
                a = (int((qa[au] - u0) * density), int((qa[av] - v0) * density))
                b = (int((qb[au] - u0) * density), int((qb[av] - v0) * density))
                cv2.line(shown, a, b, colour, 2)
                middle = ((a[0] + b[0]) // 2, (a[1] + b[1]) // 2)
                cv2.putText(shown, f'{difference:.0f}', middle, cv2.FONT_HERSHEY_SIMPLEX, 0.4, colour, 1, cv2.LINE_AA)
            Image.fromarray(shown).save(EDGE_SHOW.replace('.png', f'_{COUNT[0]}.png'))
    return finish(out, polygons, au, av, u0, v0, density, width, height)


def blend_group(polygons, dump, cache, au, av, u0, v0, density, width, height, shapes, step, hard):
    """A group's polygons drawn and blended by the pyramid over the whole canvas: (picture, where its polygons lie, the
    level-0 weight of its masks)."""
    acc = [np.zeros(s + (3,), np.float32) for s in shapes]
    wacc = [np.zeros(s, np.float32) for s in shapes]
    cover = np.zeros((height, width), bool)
    for p in polygons:
        page = page_image(dump, p['page'], cache)
        scale = page.shape[0] / 256
        tus = [q[3] for q in p['corners']]
        tvs = [q[4] for q in p['corners']]
        rect = (min(tus), min(tvs), max(tus) + 1, max(tvs) + 1)
        px = [(q[au] - u0) * density for q in p['corners']]
        pz = [(q[av] - v0) * density for q in p['corners']]
        left = max(0, int(np.floor((min(px) - APRON) / step)) * step)
        top = max(0, int(np.floor((min(pz) - APRON) / step)) * step)
        right = min(width, int(np.ceil((max(px) + APRON) / step)) * step)
        bottom = min(height, int(np.ceil((max(pz) + APRON) / step)) * step)
        if right <= left or bottom <= top:
            continue
        gx, gz = np.meshgrid(np.arange(left, right) + 0.5, np.arange(top, bottom) + 0.5)
        image = np.zeros((bottom - top, right - left, 3), np.float32)
        mask = np.zeros((bottom - top, right - left), np.float32)
        nearest = np.full(mask.shape, np.inf, np.float32)
        for tri in triangles(p):
            src = np.array([[(q[au] - u0) * density, (q[av] - v0) * density] for q in tri], np.float64)
            if abs(np.linalg.det(np.c_[src, np.ones(3)])) < 1e-6:
                continue
            dst = np.array([[q[3] + 0.5, q[4] + 0.5] for q in tri], np.float64)
            m = np.linalg.solve(np.c_[src, np.ones(3)], dst)
            uv = np.stack([gx * m[0, 0] + gz * m[1, 0] + m[2, 0], gx * m[0, 1] + gz * m[1, 1] + m[2, 1]], axis=-1)
            t = np.linalg.solve(np.c_[src, np.ones(3)], np.eye(3))
            bary = np.stack([gx * t[0, k] + gz * t[1, k] + t[2, k] for k in range(3)], axis=-1)
            outside = np.clip(-bary, 0, None).sum(axis=-1)
            take = outside < nearest
            nearest = np.where(take, outside, nearest)
            drawn = sample(page, scale, rect, uv)
            image[take] = drawn[take]
            mask = np.maximum(mask, (outside <= 1e-6).astype(np.float32))
        inside = mask > 0.5
        cover[top:bottom, left:right] |= inside
        if hard is not None:
            hard[top:bottom, left:right][inside] = image[inside]
        lap = laplacian_pyramid(image, LEVELS)
        gm = gaussian_pyramid(mask, LEVELS)
        for k in range(LEVELS + 1):
            y0, x0k = top >> k, left >> k
            h, w = gm[k].shape
            acc[k][y0:y0 + h, x0k:x0k + w] += lap[k] * gm[k][..., None]
            wacc[k][y0:y0 + h, x0k:x0k + w] += gm[k]
    blended = [acc[k] / np.maximum(wacc[k], 1e-6)[..., None] for k in range(LEVELS + 1)]
    out = blended[-1]
    for k in range(LEVELS - 1, -1, -1):
        out = cv2.pyrUp(out, dstsize=(shapes[k][1], shapes[k][0])) + blended[k]
    return out, cover, wacc[0]


def finish(out, polygons, au, av, u0, v0, density, width, height):
    """The chart's picture cut to its polygons (MARGIN kept, sides of 4) and the build's answer."""
    # Only the polygons' own place is ever sampled: the apron the blending needed is cut off (MARGIN pixels kept, the
    # sides multiples of 4 for BC7's blocks), and the picture is opaque throughout.
    xs = [(q[au] - u0) * density for p in polygons for q in p['corners']]
    ys = [(q[av] - v0) * density for p in polygons for q in p['corners']]
    left, top = max(0, (int(min(xs)) - MARGIN) // 4 * 4), max(0, (int(min(ys)) - MARGIN) // 4 * 4)
    right, bottom = min(width, -(-(int(max(xs)) + 1 + MARGIN) // 4) * 4), min(height, -(-(int(max(ys)) + 1 + MARGIN) // 4) * 4)
    out = out[top:bottom, left:right]
    picture = np.dstack([np.clip(out, 0, 255).astype(np.uint8), np.full(out.shape[:2], 255, np.uint8)])
    return picture, u0 + left / density, v0 + top / density, density, sorted({p['number']: p['page'].split(':')[1] for p in polygons}.items())


def pack(sizes):
    """Pictures of the given (height, width) laid on sheets of at most SHEET a side, in rows, the tall ones first; one
    larger than that has a sheet of its own. Returns the sheets [[rows state, array]] and each picture's (sheet, x, y)."""
    sheets, places = [], [None] * len(sizes)
    rows = []   # per open sheet: [sheet number, y of the row, its height, x used, y used below the row]
    for index in sorted(range(len(sizes)), key=lambda i: (-sizes[i][0], -sizes[i][1])):
        h, w = sizes[index]
        if h > SHEET or w > SHEET:
            sheets.append([None, np.zeros((h, w, 4), np.uint8)])
            places[index] = (len(sheets) - 1, 0, 0)
            continue
        for row in rows:
            if row[3] + w <= SHEET and h <= row[2]:
                places[index] = (row[0], row[3], row[1])
                row[3] += w
                break
        else:
            # A new row: under the last one of a sheet with room, else on a new sheet.
            for number, (used, _) in enumerate(sheets):
                if used is not None and used[0] + h <= SHEET:
                    rows.append([number, used[0], h, w, 0])
                    places[index] = (number, 0, used[0])
                    used[0] += h
                    break
            else:
                sheets.append([[h], np.zeros((SHEET, SHEET, 4), np.uint8)])
                rows.append([len(sheets) - 1, 0, h, w, 0])
                places[index] = (len(sheets) - 1, 0, 0)
    # A sheet as high and wide as what lies on it (multiples of 4).
    for number, (used, sheet) in enumerate(sheets):
        if used is not None:
            wide = max((row[3] for row in rows if row[0] == number), default=4)
            sheets[number][1] = sheet[:used[0], :wide]
    return sheets, places


def main():
    global EDGE_LIMIT, EDGE_LOG
    ap = argparse.ArgumentParser()
    ap.add_argument('--dumps', required=True, help='a dump folder, or a folder of them')
    ap.add_argument('--out', required=True)
    ap.add_argument('--only', help='a file of part shapes, one a line: only these parts are built (the others have their charts from another map)')
    ap.add_argument('--edge-limit', type=lambda v: None if v == 'none' else float(v), default=EDGE_LIMIT,
                    help='made boundaries: an edge whose sides differ more is not blended across ("none": every edge blended, the old way)')
    ap.add_argument('--edges', default=EDGE_LOG, help='a CSV every edge difference is appended to (for the measure)')
    ap.add_argument('--keep-cut-outs', action='store_true', help='sew the cut-outs an old dump holds (the old way)')
    a = ap.parse_args()
    EDGE_LIMIT, EDGE_LOG = a.edge_limit, a.edges
    only = set(open(a.only).read().split()) if a.only else None
    folders = [a.dumps] if os.path.exists(os.path.join(a.dumps, 'ground.jsonl')) else [
        os.path.join(a.dumps, f) for f in sorted(os.listdir(a.dumps)) if os.path.exists(os.path.join(a.dumps, f, 'ground.jsonl'))]
    # Each part from the dump that saw the most of its polygons.
    best = {}
    alpha, dropped = {}, 0
    for folder in folders:
        parts = collections.defaultdict(list)
        for line in open(os.path.join(folder, 'ground.jsonl')):
            p = json.loads(line)
            if not a.keep_cut_outs and cut_out(folder, p, alpha):
                dropped += 1
                continue
            parts[(p['shape'], p['slot'], p['bone'])].append(p)
        alpha.clear()
        for key, members in parts.items():
            if key not in best or len(members) > len(best[key][1]):
                best[key] = (folder, members)
    os.makedirs(a.out, exist_ok=True)
    cache, made = {}, []
    for (shape, slot, bone), (folder, members) in sorted(best.items()):
        if only is not None and shape not in only:
            continue
        for face, chart in sorted(charts(members), key=lambda item: -len(item[1])):
            if len(chart) < MIN_POLYGONS:
                continue
            au, av = PLANES[face // 2]
            built = build(chart, folder, cache, au, av, os.path.basename(os.path.normpath(folder)))
            if built is not None:
                made.append((shape, slot, bone, au, av) + built)
        cache.clear()
    # The charts on sheets (Godot draws a mesh of at most 256 surfaces, a picture each: a large map has more charts).
    sheets, places = pack([item[5].shape[:2] for item in made])
    lines = []
    for item, (sheet, x, y) in zip(made, places):
        shape, slot, bone, au, av, picture, u0, v0, density, numbers = item
        sheets[sheet][1][y:y + picture.shape[0], x:x + picture.shape[1]] = picture
        pages = sorted({page for _, page in numbers})
        lines.append(f"{shape} {slot} {bone} sheet_{sheet}.png {au} {av} {u0 - x / density:.3f} {v0 - y / density:.3f} {density:.6f} {sheets[sheet][1].shape[1]} {sheets[sheet][1].shape[0]} "
                     f"{','.join(str(n) for n, _ in numbers)} {','.join(pages)} {','.join(str(pages.index(page)) for _, page in numbers)}")
    for number, (_, sheet) in enumerate(sheets):
        Image.fromarray(sheet).save(os.path.join(a.out, f'sheet_{number}.png'), compress_level=1)
        print(f'sheet_{number}.png: {sheet.shape[1]}x{sheet.shape[0]}', flush=True)
    with open(os.path.join(a.out, 'index.txt'), 'w', encoding='ascii', newline='\n') as file:
        file.write('# shape slot bone picture axis_u axis_v u0 v0 pixels_per_unit width height numbers pages which (tools/ground_whole.py)\n')
        file.write(''.join(line + '\n' for line in lines))
    print(len(lines), 'charts ->', a.out, f'({dropped} cut-out polygons left out)')


if __name__ == '__main__':
    main()
