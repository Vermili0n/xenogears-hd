"""Whole frames for a sprite set's other palettes (08.12.2026): the NPC and monster groups' whole frames (frames\\, by
out\\whole_frames\\batch_groups.py) were drawn from each set's first palette, the layout's; the game shows the same
sprite set with another of its palettes for another person (Yggdrasil's crew on map 290: three of them), and the frame's
signature - the bridge's WholeFrameSignature, which hashes the texels' colours - then differs, so the frame is drawn in
pieces though its picture is there. Each picture of a group is written again for each other palette of its sprite
folder (pal.json's palettes_raw): every pixel recoloured by the palette index its colour is nearest to among the
frame's own colours under the first palette (the index's colour under the other palette less its colour under the
first, added), its alpha kept; and indexed by the signature the core builds under that palette (the layout's parts
drawn through it, page.npy's indices), plain and mirrored.

Writes <out>/<group>/<picture stem>_p<k>.png and <out>/<group>/index.txt (the format of tools/whole_frames.py), a group's
folder only where it has something; frames\\ is only read. The bridge takes <out> after frames\\ in XENO_WHOLE_FRAMES
(several folders separated by ';').

  py -3.10 tools/whole_palettes.py --frames frames --out frames_work [--groups m_7d6f0879d1,...] [--workers 6]
"""
import argparse
import json
import multiprocessing
import os
import re
import sys
import time

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import whole_compose  # noqa: E402
import whole_frames  # noqa: E402

BLOCK = re.compile(r'r(\d)x([0-9a-f]+)y([0-9a-f]+)w([0-9a-f]+)h([0-9a-f]+)')
PICTURE = re.compile(r'(.+)_(\d{3})\.png$')


def colours_of(raw):
    """A palette's 15-bit colours as 8-bit RGB (the bridge's TexelColor: c * 255 // 31) and which are transparent (0)."""
    c = np.array(raw, np.int64)
    rgb = np.stack([(c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31], -1)
    return rgb, c == 0


def frame_parts(layout, page, raws, setkey, fi, palette):
    """The layout frame's parts as they show through one palette (None: each part's own CLUT), and each one's indices."""
    out, indices = [], []
    for p in layout[setkey]['frames'][fi]:
        r, x, y, w, h = BLOCK.match(p['block']).groups()
        x, y, w, h = int(x, 16), int(y, 16), int(w, 16), int(h, 16)
        # a battle set keeps one page per texture (pages.npz, the block's r<k>): page is then their list
        index = (page[int(r)] if isinstance(page, list) else page)[y:y + h, x:x + w]
        rgb, clear = colours_of(raws[palette if palette is not None else p['clut']])
        image = np.zeros((h, w, 4), np.uint8)
        image[..., :3] = rgb[index]
        image[..., 3] = np.where(clear[index], 0, 255)
        if p['flipx']:
            image, index = image[:, ::-1], index[:, ::-1]
        if p['flipy']:
            image, index = image[::-1], index[::-1]
        px, py = p['dx'] + p['mx'], p['dy'] + p['my']
        out.append((px, py, px + w, py + h, image))
        indices.append(index)
    return out, indices


def recolour(picture, used, first, other):
    """A picture drawn under the first palette in the other: each pixel by its nearest used index's colour shift."""
    rgb = picture[..., :3].astype(np.int32)
    used = sorted(used)
    c0 = first[used].astype(np.int32)
    shift = other[used].astype(np.int32) - c0
    distance = ((rgb[..., None, :] - c0[None, None, :, :]) ** 2).sum(-1)
    nearest = distance.argmin(-1)
    out = picture.copy()
    out[..., :3] = np.clip(rgb + shift[nearest], 0, 255).astype(np.uint8)
    # A transparent pixel stays (0, 0, 0, 0): the display's only transparent colour (08.12.2026: the shift of the
    # nearest index's colour gave them a colour with alpha 0, and the whole frame showed a dark box around the figure).
    out[out[..., 3] == 0] = 0
    return out


def colour_shift(parts, parts_k):
    """The first palette's colours of a frame's parts and their shift to another palette's, from the two palettes'
    part pictures (the same texels: each colour's most frequent counterpart)."""
    pairs = {}
    for a, b in zip(parts, parts_k):
        ia, ib = a[4], b[4]
        if ia.shape != ib.shape:
            return None, None
        seen = ia[..., 3] > 0
        for c0, c1 in zip(map(tuple, ia[seen][:, :3]), map(tuple, ib[seen][:, :3])):
            pairs.setdefault(c0, {}).setdefault(c1, 0)
            pairs[c0][c1] += 1
    if not pairs:
        return None, None
    first = np.array(list(pairs), np.int32)
    other = np.array([max(v, key=v.get) for v in pairs.values()], np.int32)
    return first, other - first


def run_parts(job, sprite, layout, began):
    """A sprite folder of the disc1_full format (no pal.json, no page.npy: its palettes only as part pictures,
    parts/<block>-<palette>.png): each picture recoloured by the colour shift between the two palettes' part pictures,
    indexed by the signature of the parts under the other palette (tools/whole_frames.py's layout_parts)."""
    group, folder, frames, out, known = job
    lines = [line.split() for line in open(os.path.join(frames, group, 'index.txt'), encoding='ascii') if line.strip() and not line.startswith('#')]
    index, made, mixed, cache, many = {}, 0, 0, {}, 0
    for sig, name, x0, y0, x1, y1, mirror in lines:
        match = PICTURE.match(name)
        if mirror != '0' or not match or match.group(1) not in layout:
            continue
        setkey, fi = match.group(1), int(match.group(2))
        palettes = layout[setkey]['palettes']
        if fi >= len(layout[setkey]['frames']) or len(palettes) < 2:
            continue
        many += 1
        cluts = {p['clut'] for p in layout[setkey]['frames'][fi]}
        if len(cluts) != 1:
            mixed += 1
            continue
        own = cluts.pop()
        try:
            parts = whole_frames.layout_parts(sprite, layout, setkey, fi, cache)
        except FileNotFoundError:
            continue
        if f'{whole_frames.signature(parts):016x}' != sig:
            continue
        picture = None
        for k in range(len(palettes)):
            if k == own:
                continue
            frame_k = [dict(p, clut=k) for p in layout[setkey]['frames'][fi]]
            try:
                parts_k = whole_frames.layout_parts(sprite, {setkey: {'palettes': palettes, 'frames': {fi: frame_k}}}, setkey, fi, cache)
            except FileNotFoundError:
                continue
            plain = f'{whole_frames.signature(parts_k):016x}'
            mirrored = f'{whole_frames.signature(whole_frames.mirrored(parts_k)):016x}'
            if plain in known or plain in index:
                continue
            c0, shift = colour_shift(parts, parts_k)
            if c0 is None:
                continue
            if picture is None:
                picture = np.array(Image.open(os.path.join(frames, group, name)).convert('RGBA'))
            rgb = picture[..., :3].astype(np.int32)
            nearest = ((rgb[..., None, :] - c0[None, None, :, :]) ** 2).sum(-1).argmin(-1)
            recoloured = picture.copy()
            recoloured[..., :3] = np.clip(rgb + shift[nearest], 0, 255).astype(np.uint8)
            target = f'{os.path.splitext(name)[0]}_p{k}.png'
            os.makedirs(os.path.join(out, group), exist_ok=True)
            Image.fromarray(recoloured).save(os.path.join(out, group, target), compress_level=6)
            index[plain] = (target, x0, y0, x1, y1, '0')
            index.setdefault(mirrored, (target, str(-int(x1)), y0, str(-int(x0)), y1, '1'))
            made += 1
    if not many:
        return group, 'one palette (part pictures)', 0, 0
    if index:
        with open(os.path.join(out, group, 'index.txt'), 'w', encoding='ascii', newline='\n') as file:
            file.write('# signature picture x0 y0 x1 y1 mirror (tools/whole_palettes.py: the frames of frames\\' + group + ' under the sprite set\'s other palettes, from its part pictures)\n')
            for sig, entry in sorted(index.items()):
                file.write(sig + ' ' + ' '.join(entry) + '\n')
    return group, f'{made} pictures from part pictures, {mixed} frames of several CLUTs left, {time.time() - began:.0f} s', made, mixed


def sprite_folders():
    """Each group's sprite folder (whole_compose's render meta: the group's renders name it)."""
    meta = json.load(open(os.path.join(whole_compose.RENDER, 'meta.json')))
    folders = {}
    for name, m in meta.items():
        folders.setdefault(name.split('__')[0], set()).add(m['hero_dir'])
    return {group: next(iter(dirs)) for group, dirs in folders.items() if len(dirs) == 1}


def run(job):
    group, folder, frames, out, known = job
    began = time.time()
    try:
        sprite = os.path.join(whole_compose.SPRITES, folder)
        layout = json.load(open(os.path.join(sprite, 'layout.json')))
        pages = os.path.join(sprite, 'pages.npz')
        if not os.path.exists(os.path.join(sprite, 'pal.json')) or not (os.path.exists(os.path.join(sprite, 'page.npy')) or os.path.exists(pages)):
            return run_parts(job, sprite, layout, began)
        raws = json.load(open(os.path.join(sprite, 'pal.json')))['palettes_raw']
        if os.path.exists(os.path.join(sprite, 'page.npy')):
            page = np.load(os.path.join(sprite, 'page.npy'))
        else:
            stored = np.load(pages)
            page = [stored[f'arr_{i}'] for i in range(len(stored.files))]
        if len(raws) < 2:
            return group, 'one palette', 0, 0
        lines = [line.split() for line in open(os.path.join(frames, group, 'index.txt'), encoding='ascii') if line.strip() and not line.startswith('#')]
        index, made, mixed = {}, 0, 0
        for sig, name, x0, y0, x1, y1, mirror in lines:
            match = PICTURE.match(name)
            if mirror != '0' or not match or match.group(1) not in layout:
                continue
            setkey, fi = match.group(1), int(match.group(2))
            if fi >= len(layout[setkey]['frames']):
                continue
            cluts = {p['clut'] for p in layout[setkey]['frames'][fi]}
            if len(cluts) != 1:
                mixed += 1
                continue
            own = cluts.pop()
            # The picture is the frame under its own CLUT only if that is the signature it is listed under.
            parts, indices = frame_parts(layout, page, raws, setkey, fi, None)
            if f'{whole_frames.signature(parts):016x}' != sig:
                continue
            used = set(int(v) for index_ in indices for v in np.unique(index_)) - {i for i in range(len(raws[own])) if raws[own][i] == 0}
            picture = None
            first, _ = colours_of(raws[own])
            for k in range(len(raws)):
                if k == own:
                    continue
                other, _ = colours_of(raws[k])
                parts_k, _ = frame_parts(layout, page, raws, setkey, fi, k)
                plain = f'{whole_frames.signature(parts_k):016x}'
                mirrored = f'{whole_frames.signature(whole_frames.mirrored(parts_k)):016x}'
                if plain in known or plain in index:
                    continue
                if picture is None:
                    picture = np.array(Image.open(os.path.join(frames, group, name)).convert('RGBA'))
                target = f'{os.path.splitext(name)[0]}_p{k}.png'
                os.makedirs(os.path.join(out, group), exist_ok=True)
                Image.fromarray(recolour(picture, used, first, other)).save(os.path.join(out, group, target), compress_level=6)
                index[plain] = (target, x0, y0, x1, y1, '0')
                index.setdefault(mirrored, (target, str(-int(x1)), y0, str(-int(x0)), y1, '1'))
                made += 1
        if index:
            with open(os.path.join(out, group, 'index.txt'), 'w', encoding='ascii', newline='\n') as file:
                file.write('# signature picture x0 y0 x1 y1 mirror (tools/whole_palettes.py: the frames of frames\\' + group + ' under the sprite set\'s other palettes)\n')
                for sig, entry in sorted(index.items()):
                    file.write(sig + ' ' + ' '.join(entry) + '\n')
        return group, f'{made} pictures, {len(raws)} palettes, {mixed} frames of several CLUTs left, {time.time() - began:.0f} s', made, mixed
    except Exception as error:  # one group's failure is noted, the rest go on
        return group, f'failed: {type(error).__name__}: {error}', 0, 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--frames', default='frames')
    ap.add_argument('--out', default='frames_work')
    ap.add_argument('--groups', default='', help='only these groups (comma-separated)')
    ap.add_argument('--workers', type=int, default=6)
    a = ap.parse_args()
    folders = sprite_folders()
    wanted = set(a.groups.split(',')) if a.groups else None
    # Every signature frames\ already has: a variant that is the same as another listed frame is not written twice.
    known = set()
    for group in os.listdir(a.frames):
        path = os.path.join(a.frames, group, 'index.txt')
        if os.path.exists(path):
            known.update(line.split()[0] for line in open(path, encoding='ascii') if line.strip() and not line.startswith('#'))
    jobs = [(g, folders[g], a.frames, a.out, known) for g in sorted(os.listdir(a.frames))
            if os.path.exists(os.path.join(a.frames, g, 'index.txt')) and g in folders and (wanted is None or g in wanted)]
    print(f'{len(jobs)} groups', flush=True)
    made = mixed = 0
    with multiprocessing.Pool(a.workers) as pool:
        for done, (group, what, count, left) in enumerate(pool.imap_unordered(run, jobs), 1):
            made += count
            mixed += left
            print(f'{done}/{len(jobs)} {group}: {what}', flush=True)
    print(f'pictures {made}, frames of several CLUTs left {mixed}')


if __name__ == '__main__':
    main()
