"""Whole frames for the bridge (07.12.2026): a hero's frames redrawn whole (the LoRA's, a whole multiple of the
frame's size, each the frame's box as the disc's layout assembles it) put where the bridge finds them by what the game
draws, so a frame shows as one picture and not as pieces cut along the old grid (their seams).

A picture's outline: with --renders, the LoRA's own (the render the frame was composed from, its figure over magenta,
placed as the composer placed it: the frame's box at 8x, centred, feet at row 500, shrunk to fit), within the sprite's
silhouette grown by a pixel; past the silhouette the render's colours (the frame holds a smear there), and the magenta
the render's rim took in taken out near the edge. Without a render, the sprite's own alpha (in steps of its pixels)
blurred by half a sprite pixel and cut at half, so the steps run as slopes. What is transparent then is (0, 0, 0, 0),
the display's only transparent colour.

A frame is known by its signature: its parts as they show, order aside - each part's rectangle in the sprite's own
pixels from its feet and its texels as they face (transparent ones blank) - FNV-64 as the bridge's WholeFrameSignature
computes it. From the layout each frame gives two: as laid out and mirrored (the sprite facing the other way).
Frames of the same parts and texels share one signature, and so one picture.

Writes <out>/index.txt, a line per signature: "<signature> <picture> <x0> <y0> <x1> <y1> <mirror>", the picture's
rectangle in the sprite's pixels as it shows, mirror 1 when it is drawn flipped, and the pictures (<set>_<frame>.png).

  python tools/whole_frames.py --hero <extracted hero dir> --frames <redrawn frames dir> --sets 427_0 --out frames/fei
      [--renders <render dir> --render-name h_fei__{set}_{frame:03d}.png]
--check <frames.jsonl>: the recorder's frames of those sets found by signature (how many, which none).
"""
import argparse
import json
import os
import re
import struct

import cv2
import numpy as np
from PIL import Image

FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211
MASK = (1 << 64) - 1
SMOOTH = 0.5  # the outline's blur, in sprite pixels
WHO = re.compile(r'\(set (\d+_\d+)\), frame \d+ \(layout frame (\d+)\)')


def fnv64(data, value=FNV_OFFSET):
    for byte in data:
        value = ((value ^ byte) * FNV_PRIME) & MASK
    return value


def signature(parts):
    """parts: (x0, y0, x1, y1, rgba h x w x 4 uint8) as they show. The bridge's WholeFrameSignature."""
    items = []
    for x0, y0, x1, y1, rgba in parts:
        image = np.ascontiguousarray(rgba, dtype=np.uint8).copy()
        image[image[..., 3] == 0] = 0
        h, w = image.shape[:2]
        texels = fnv64(struct.pack('<ii', w, h) + image.tobytes())
        items.append((x0, y0, x1, y1, texels))
    items.sort()
    data = struct.pack('<I', len(items)) + b''.join(struct.pack('<iiiiQ', *item) for item in items)
    return fnv64(data)


def layout_parts(hero, layout, setkey, fi, cache):
    out = []
    frames = layout[setkey]
    for p in frames['frames'][fi]:
        pal = frames['palettes'][min(p['clut'], len(frames['palettes']) - 1)]
        name = f"{p['block']}-{pal}"
        if name not in cache:
            cache[name] = np.array(Image.open(os.path.join(hero, 'parts', name + '.png')).convert('RGBA'))
        image = cache[name]
        if p['flipx']:
            image = image[:, ::-1]
        if p['flipy']:
            image = image[::-1]
        h, w = image.shape[:2]
        x, y = p['dx'] + p['mx'], p['dy'] + p['my']
        out.append((x, y, x + w, y + h, image))
    return out


def mirrored(parts):
    return [(-x1, y0, -x0, y1, image[:, ::-1]) for x0, y0, x1, y1, image in parts]


def recorded_parts(record):
    """A recorder line's parts as they show (the bridge's rule): texels run from u0 to u1 between corners 0 and 1, so
    a part whose corners run the other way along x than its texels shows them flipped (likewise v and y)."""
    out = []
    for part in record['parts']:
        w, h = part['w'], part['h']
        image = np.frombuffer(bytes.fromhex(part['texels']), np.uint8).reshape(h, w, 4)
        own = part['own']
        if (own[1][0] - own[0][0]) * (part['u1'] - part['u0']) < 0:
            image = image[:, ::-1]
        if (own[2][1] - own[0][1]) * (part['v1'] - part['v0']) < 0:
            image = image[::-1]
        xs, ys = [c[0] for c in own], [c[1] for c in own]
        unit = (max(xs) - min(xs)) / w
        out.append(tuple(int(round(v / unit)) for v in (min(xs), min(ys), max(xs), max(ys))) + (image,))
    return out


def figure(rgb):
    """How much a render's pixel is the figure, 0..1: green below red and blue is the magenta background."""
    r, g, b = (rgb[..., k].astype(np.float32) for k in range(3))
    return 1.0 - np.clip((np.minimum(r, b) - g - 40.0) / 120.0, 0.0, 1.0)


def render_on_box(path, width, height):
    """A render's pixels on the frame's box at 8x, width x height (the composer's placement, compose_set.py)."""
    k = min(500 / height, 512 / width, 1.0)
    image = Image.open(path).convert('RGB')
    if k < 1.0:
        w2, h2 = int(width * k), int(height * k)
        box = ((512 - w2) // 2, 500 - h2, (512 - w2) // 2 + w2, 500)
        return np.array(image.crop(box).resize((width, height), Image.LANCZOS))
    x0 = (512 - width) // 2
    return np.array(image)[500 - height:500, x0:x0 + width].copy()


def outline(source, scale, path, render=None, placed=False):
    """The picture with its outline (the render's figure, or the sprite's smoothed: SMOOTH) and its transparent
    pixels all zeros, written to path."""
    image = np.array(Image.open(source).convert('RGBA'))
    sil = image[..., 3] > 0
    if render is None:
        alpha = cv2.GaussianBlur(sil.astype(np.float32), (0, 0), SMOOTH * scale) >= 0.5
    else:
        height, width = image.shape[:2]
        drawn = np.array(Image.open(render).convert('RGB')) if placed else render_on_box(render, width // scale * 8, height // scale * 8)
        drawn = cv2.resize(drawn, (width, height), interpolation=cv2.INTER_AREA) if scale != 8 else drawn
        fig = cv2.GaussianBlur(figure(drawn), (0, 0), 0.2 * scale) >= 0.5
        # The silhouette grown by about a sprite pixel, round (a square growth keeps its steps).
        near = cv2.GaussianBlur(sil.astype(np.float32), (0, 0), 0.8 * scale) >= 0.12
        alpha = cv2.GaussianBlur((fig & near).astype(np.float32), (0, 0), 0.4 * scale) >= 0.5
        past = alpha & ~sil
        image[past, :3] = drawn[past]
        # The rim's magenta: near the edge, red and blue above green by more than the rest of the pixel holds.
        edge = alpha & ~(cv2.erode(alpha.astype(np.uint8), np.ones((3, 3), np.uint8), iterations=max(1, scale // 4)) > 0)
        rgb = image[..., :3].astype(np.int32)
        spill = np.clip(np.minimum(rgb[..., 0], rgb[..., 2]) - rgb[..., 1] - 16, 0, None)
        rgb[..., 0] -= np.where(edge, spill, 0)
        rgb[..., 2] -= np.where(edge, spill, 0)
        image[..., :3] = np.clip(rgb, 0, 255).astype(np.uint8)
        # The render's background left inside the figure (a hole the composer's fill missed): from its neighbours.
        rgb = image[..., :3].astype(np.int32)
        low = np.minimum(rgb[..., 0], rgb[..., 2])
        hole = alpha & (low > 150) & (rgb[..., 1] * 2 < low)
        if hole.any():
            hole = cv2.dilate(hole.astype(np.uint8), np.ones((3, 3), np.uint8)) > 0
            image[..., :3] = cv2.inpaint(np.ascontiguousarray(image[..., :3]), (hole & alpha).astype(np.uint8) * 255, 3, cv2.INPAINT_TELEA)
    image[..., 3] = np.where(alpha, 255, 0)
    image[image[..., 3] == 0] = 0
    Image.fromarray(image).save(path)


def build(hero, frames, sets, out, renders='', render_name='{set}_{frame:03d}.png', placed=False, parts_of=None):
    """The pictures of the layout's frames found in frames, outlined, with out/index.txt. renders: the renders' folder
    (with render_name), or a function (set, frame) -> a render's path or ''. Returns (index, known, pictures outlined
    by a render, skipped). parts_of: a function (set, frame) -> the frame's parts or None, asked when the layout names a
    part the folder does not have (a piece the extraction did not resolve)."""
    layout = json.load(open(os.path.join(hero, 'layout.json')))
    cache = {}
    os.makedirs(out, exist_ok=True)
    index, known, skipped = {}, {}, []
    rendered = 0
    for setkey in sets:
        for fi in range(len(layout[setkey]['frames'])):
            try:
                parts = layout_parts(hero, layout, setkey, fi, cache)
            except FileNotFoundError as missing:
                parts = parts_of(setkey, fi) if parts_of else None
                if parts is None:
                    skipped.append(f'{setkey}_{fi:03d}: no part {os.path.basename(missing.filename)}')
                    continue
            if not parts:
                continue
            x0, y0 = min(p[0] for p in parts), min(p[1] for p in parts)
            x1, y1 = max(p[2] for p in parts), max(p[3] for p in parts)
            plain, mirror = signature(parts), signature(mirrored(parts))
            known.setdefault(plain, (setkey, fi))
            known.setdefault(mirror, (setkey, fi))
            name = f'{setkey}_{fi:03d}.png'
            source = os.path.join(frames, name)
            if not os.path.exists(source):
                continue
            size = Image.open(source).size
            scale = size[0] // (x1 - x0)
            if scale < 1 or size != ((x1 - x0) * scale, (y1 - y0) * scale):
                skipped.append(f'{name} {size} vs box {x1 - x0}x{y1 - y0}')
                continue
            render = renders(setkey, fi) if callable(renders) else os.path.join(renders, render_name.format(set=setkey, frame=fi)) if renders else ''
            has_render = bool(render) and os.path.exists(render)
            outline(source, scale, os.path.join(out, name), render if has_render else None, placed)
            rendered += 1 if has_render else 0
            index.setdefault(plain, (name, x0, y0, x1, y1, 0))
            index.setdefault(mirror, (name, -x1, y0, -x0, y1, 1))
    with open(os.path.join(out, 'index.txt'), 'w', encoding='ascii', newline='\n') as file:
        file.write('# signature picture x0 y0 x1 y1 mirror (tools/whole_frames.py)\n')
        for sig, (name, x0, y0, x1, y1, mirror) in sorted(index.items()):
            file.write(f'{sig:016x} {name} {x0} {y0} {x1} {y1} {mirror}\n')
    return index, known, rendered, skipped


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--hero', required=True)
    ap.add_argument('--frames', required=True)
    ap.add_argument('--sets', required=True, help='comma-separated, e.g. 427_0')
    ap.add_argument('--out', required=True)
    ap.add_argument('--renders', default='', help="the renders the frames were composed from (their outline)")
    ap.add_argument('--render-name', default='{set}_{frame:03d}.png', help="a render's file name, e.g. h_fei__{set}_{frame:03d}.png")
    ap.add_argument('--render-placed', action='store_true', help='the renders are on the frame box at 8x already (tools/whole_compose.py --grids)')
    ap.add_argument('--check', default='', help='recorder frames.jsonl to look up (comma-separated)')
    a = ap.parse_args()
    index, known, rendered, skipped = build(a.hero, a.frames, a.sets.split(','), a.out, a.renders, a.render_name, a.render_placed)
    pictures = len({entry[0] for entry in index.values()})
    print(f'{pictures} pictures ({rendered} outlined by their render), {len(index)} signatures -> {a.out}; skipped {len(skipped)}')
    for line in skipped[:10]:
        print('  skipped', line)
    if a.check:
        sets = set(a.sets.split(','))
        counts = {'picture': 0, 'frame without picture': 0, 'unknown': 0}
        for path in a.check.split(','):
            for line in open(path, encoding='utf-8'):
                record = json.loads(line)
                match = WHO.search(record.get('who', ''))
                if record['kind'] != 'field' or not match or match.group(1) not in sets or 'another file' in record['who']:
                    continue
                sig = signature(recorded_parts(record))
                counts['picture' if sig in index else 'frame without picture' if sig in known else 'unknown'] += 1
        print('recorded frames:', counts)


if __name__ == '__main__':
    main()
