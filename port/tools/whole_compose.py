"""A hero's frames composed whole again for the bridge (07.12.2026): the past campaign's composer
(xeno_sprites/tools/compose_set.py: the LoRA's full-frame render at 8x, its 16x head pass pasted over the head, the
colours matched to the sprite's) with one change - the head pass is blended in softly across the parts' borders too.
The composer pasted it hard there (the pack's pieces were separate pictures, cut along those borders anyway); a whole
frame shows that border as a seam across the shoulders or the ponytail.

Writes <out>/<set>_<frame>.png (RGBA, 8x of the frame's box, alpha the sprite's silhouette as the composer's frames
have it; tools/whole_frames.py then gives the outline), the frames' duplicates too.

  python tools/whole_compose.py --name h_fei --out <out folder> [--only 427_0:41,427_0:189]
"""
import argparse
import json
import os
import sys

import cv2
import numpy as np
from PIL import Image

# The sprite campaign's folder (the extracted sets, the renders): XENO_SPRITES, else xeno_sprites beside this project.
SPRITES = os.environ.get('XENO_SPRITES') or os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'xeno_sprites')
sys.path.insert(0, os.path.join(SPRITES, 'tools'))
from ai_redraw import Hero  # noqa: E402
from color_local import anchor_match, local_match, teacher_offsets  # noqa: E402
from compose_set import GATE, consistency, defringe, head_group_mask, window_weight  # noqa: E402
from make_grids import frame_rgba  # noqa: E402
from make_pairs_v3 import HEAD_N  # noqa: E402

RENDER = os.path.join(SPRITES, 'ai', 'prod')
RES = os.path.join(SPRITES, 'pod', 'report', 'prod', 'res_prod', 'v4')
FEATHER = 1.5  # the head pass's blend across the parts' borders, in sprite pixels


def compose(hero, name, m, offset, with_head=True, color_mode='local', picture=None):
    """compose_set.py's frame, its head blended softly (FEATHER) where it was hard; RGBA at 8x, or None. with_head,
    color_mode: the group's own (its post.log: --no-head, --color-mode). picture: the frame at 8x (RGBA) when the
    sprite folder's layout cannot build it (a piece the extraction did not resolve); the head pass then goes over
    the whole head window."""
    path = os.path.join(RES, name + '.png')
    if not os.path.exists(path):
        return None, 'no render'
    o8 = np.asarray(picture if picture is not None else frame_rgba(hero, m['set'], m['frame']))
    height, width = o8.shape[:2]
    sil = o8[..., 3] > 127
    k = min(500 / height, 512 / width, 1.0)
    if k < 1.0:
        w2, h2 = int(width * k), int(height * k)
        box = ((512 - w2) // 2, 500 - h2, (512 - w2) // 2 + w2, 500)
        full = np.array(Image.open(path).convert('RGB').crop(box).resize((width, height), Image.LANCZOS))
    else:
        x0 = (512 - width) // 2
        full = np.asarray(Image.open(path).convert('RGB'))[500 - height:500, x0:x0 + width].copy()
    head = 'none'
    head_path = os.path.join(RES, name + '__head.png')
    if with_head and m.get('head_job') and os.path.exists(head_path):
        hx, hy = m['head']
        n8 = HEAD_N * 8
        head8 = np.asarray(Image.open(head_path).convert('RGB').resize((n8, n8), Image.LANCZOS))
        if picture is None:
            pm = head_group_mask(hero, m['set'], m['frame'], hx, hy) & sil
        else:
            pm = np.zeros_like(sil)
            pm[max(0, hy * 8):max(0, hy * 8 + HEAD_N * 8), max(0, hx * 8):max(0, hx * 8 + HEAD_N * 8)] = True
            pm &= sil
        ww8 = window_weight(n8)
        X0, Y0 = hx * 8, hy * 8
        sx0, sy0, dx0, dy0 = max(0, -X0), max(0, -Y0), max(0, X0), max(0, Y0)
        ww, hh = min(n8 - sx0, width - dx0), min(n8 - sy0, height - dy0)
        if ww > 0 and hh > 0:
            sub_full = full[dy0:dy0 + hh, dx0:dx0 + ww]
            sub_head = head8[sy0:sy0 + hh, sx0:sx0 + ww]
            sub_m = pm[dy0:dy0 + hh, dx0:dx0 + ww]
            if consistency(sub_head, sub_full, sub_m) < GATE:
                soft = cv2.GaussianBlur(sub_m.astype(np.float32), (0, 0), FEATHER * 8)
                alpha = soft * ww8[sy0:sy0 + hh, sx0:sx0 + ww]
                full[dy0:dy0 + hh, dx0:dx0 + ww] = (sub_head * alpha[..., None] + sub_full * (1 - alpha[..., None])).astype(np.uint8)
                head = 'pass'
            else:
                head = 'rejected'
    full, _ = defringe(full, sil, o8[..., :3], band=12)
    if color_mode == 'anchor':
        full = anchor_match(np.ascontiguousarray(o8[..., :3]), full, sil)
    else:
        ctrl = o8[..., :3].copy()
        ctrl[~sil] = (255, 0, 255)
        outc = full.copy()
        outc[~sil] = (255, 0, 255)
        full = local_match(ctrl, outc, offset)
    band = (cv2.dilate(sil.astype(np.uint8), np.ones((3, 3), np.uint8), iterations=16) > 0) & ~sil
    full = cv2.inpaint(np.ascontiguousarray(full), band.astype(np.uint8) * 255, 3, cv2.INPAINT_TELEA)
    return np.dstack([full, np.where(sil, 255, 0).astype(np.uint8)]), head


def figure(rgb):
    """How much a render's pixel is the figure, 0..1 (tools/whole_frames.py's rule)."""
    r, g, b = (rgb[..., k].astype(np.float32) for k in range(3))
    return 1.0 - np.clip((np.minimum(r, b) - g - 40.0) / 120.0, 0.0, 1.0)


def compose_grid(hero, setkey, fi, grid_path, render_path, offset):
    """A frame from a one-cell grid's render (the LoRA's first runs, ai/klein_<hero>_lora: no head pass): the render
    placed on the frame's 8x box by where the grid holds the sprite (its figure's bounding box against the frame's),
    the composer's hole fill and colours; RGBA at 8x (alpha the silhouette) and the render on the box (RGB)."""
    o8 = np.asarray(frame_rgba(hero, setkey, fi))
    height, width = o8.shape[:2]
    sil = o8[..., 3] > 127
    grid = np.asarray(Image.open(grid_path).convert('RGB'))
    ys, xs = np.nonzero(figure(grid) > 0.5)
    sy, sx = np.nonzero(sil)
    k = ((xs.max() + 1 - xs.min()) / (sx.max() + 1 - sx.min()) + (ys.max() + 1 - ys.min()) / (sy.max() + 1 - sy.min())) / 2
    x0, y0 = xs.min() - sx.min() * k, ys.min() - sy.min() * k
    render = np.asarray(Image.open(render_path).convert('RGB'))
    map_x = (x0 + (np.arange(width, dtype=np.float32) + 0.5) * k - 0.5)[None, :].repeat(height, 0).astype(np.float32)
    map_y = (y0 + (np.arange(height, dtype=np.float32) + 0.5) * k - 0.5)[:, None].repeat(width, 1).astype(np.float32)
    placed = cv2.remap(render, map_x, map_y, cv2.INTER_LINEAR, borderValue=(255, 0, 255))
    full, _ = defringe(placed.copy(), sil, o8[..., :3], band=12)
    ctrl = o8[..., :3].copy()
    ctrl[~sil] = (255, 0, 255)
    # The render's figure past the silhouette too (tools/whole_frames.py may show it): its colours matched with the
    # rest (local_match moves every pixel of the redraw that is not magenta by its neighbourhood's difference).
    past = (figure(placed) > 0.5) & ~sil
    outc = full.copy()
    outc[~(sil | past)] = (255, 0, 255)
    full = local_match(ctrl, outc, offset)
    band = (cv2.dilate(sil.astype(np.uint8), np.ones((3, 3), np.uint8), iterations=16) > 0) & ~sil & ~past
    full = cv2.inpaint(np.ascontiguousarray(full), band.astype(np.uint8) * 255, 3, cv2.INPAINT_TELEA)
    return np.dstack([full, np.where(sil, 255, 0).astype(np.uint8)]), placed, k


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--name', default='', help='the composer group, e.g. h_fei')
    ap.add_argument('--grids', default='', help='a one-cell grid job folder instead (jobs.json, <nid>/in, <nid>/out), e.g. ai/klein_fei_lora')
    ap.add_argument('--hero', default='extracted/disc1_full/fei', help='with --grids: the sprite folder (xeno_sprites relative)')
    ap.add_argument('--sets', default='', help='with --grids: the sets, comma-separated')
    ap.add_argument('--out', required=True)
    ap.add_argument('--offset-key', default='fei')
    ap.add_argument('--only', default='', help='set:frame list')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    only = set(a.only.split(',')) if a.only else None
    offsets = teacher_offsets(os.path.join(SPRITES, 'ai', 'pairs_v3'),
                              lambda n: n.split('__')[0].split('_')[1] if n.startswith('h_') else n.split('__')[0])
    offset = offsets.get(a.offset_key, offsets.get('', [0.0, 0.0]))
    if a.grids:
        folder = os.path.join(SPRITES, a.grids)
        hero = Hero(os.path.join(SPRITES, a.hero))
        sets = set(a.sets.split(','))
        os.makedirs(os.path.join(a.out, 'renders'), exist_ok=True)
        done = 0
        for job in json.load(open(os.path.join(folder, 'jobs.json'))):
            if job['set'] not in sets or (only is not None and f"{job['set']}:{job['frame']}" not in only):
                continue
            render = os.path.join(folder, job['nid'], 'out', job['grid'] + '.png')
            if not os.path.exists(render):
                continue
            image, placed, k = compose_grid(hero, job['set'], job['frame'], os.path.join(folder, job['nid'], 'in', f"grid_{job['grid']}.png"), render, offset)
            name = f"{job['set']}_{job['frame']:03d}.png"
            Image.fromarray(image).save(os.path.join(a.out, name))
            Image.fromarray(placed).save(os.path.join(a.out, 'renders', name))
            done += 1
            if abs(k - round(k)) > 0.05:
                print(f'  {name}: the grid scale {k:.2f} is no whole one (check the place)')
        print('composed', done, '->', a.out)
        return
    meta = json.load(open(os.path.join(RENDER, 'meta.json')))
    heroes, counts = {}, {}
    for name, m in sorted(meta.items()):
        if not name.startswith(a.name + '__') or (only is not None and f"{m['set']}:{m['frame']}" not in only):
            continue
        hero = heroes.setdefault(m['hero_dir'], Hero(os.path.join(SPRITES, m['hero_dir'])))
        image, head = compose(hero, name, m, offset)
        counts[head] = counts.get(head, 0) + 1
        if image is None:
            continue
        for each in [name] + m['dups']:
            setkey, fi = each.split('__')[1].rsplit('_', 1)
            Image.fromarray(image).save(os.path.join(a.out, f'{setkey}_{int(fi):03d}.png'))
    print('composed', counts, '->', a.out)


if __name__ == '__main__':
    main()
