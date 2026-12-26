"""A small whole-frames archive laid over the pack's (10.12.2026): pictures of a fix group drawn for frames a hero's
folder also draws, given to all of those frames' signatures. Elly's forest copy of her set (frames_heroes/elly934:
the game's own copy in maps 934/936, where the developers closed a gap in her hair, drawn on the pod 01.11) did not
reach pack 1.9: frames_heroes/elly lists the copy's signatures too, and the first folder wins. Its pictures close
the gap for set 428 too (the same frames, the hair whole).

The archive is tools/pack_frames.py's format 1 (p/<hash>.webp, index.txt, no tables); the bridge reads it after the
pack's own frames and its signatures win (FSession::SetFramesFix; main.gd: data/frames_fix_2.zip of the release).

  py -3.10 tools/frames_fix.py [--out data/frames_fix_2.zip]

What goes in (FIXES): base folder, fix folder, frame pictures. A picture of the fix folder takes every signature the
base folder and the fix folder give its name, each with the fix folder's rectangle for the same mirror.
Frame 78 is left out: the forest copy's picture loses a piece between the legs (out/hero_holes/elly_fix12.png).

BORROW: frames the forest copy does not redraw (55 and 62 of the walk away, a gap of 12 sprite pixels in the hair), their
gap filled from a neighbouring frame of the same walk (the user's way), the source placed by the two rectangles and
moved to where the ring around the gap matched best (out/hero_holes/borrow.py: 55 from 57, 62 from 58, both by 12
pixels across); the picture takes its own frame's signatures.

SAME: frames shown with another frame's picture of their group (its rectangle for the same mirror). The soldiers in
white (battle group b_650887684e): their idle's frames 1-3 have a cream visor over the left eye the LoRA drew from a
few pixels the disc frames do not have as one (frame 0 has not), so it came and went; the user chose the idle from
frame 0 (10.12.2026): the soldier stands still instead of bobbing (out/soldiers/orig_vs_hd.png)."""
import argparse
import io
import os
import sys
import zipfile

import numpy as np
from PIL import Image
from scipy import ndimage

DEV = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pack_frames import WEBP, content_hash, load_rgba  # noqa: E402

FIXES = [
    ('frames_heroes/elly', 'frames_heroes/elly934', [f'428_0_{n:03d}.png' for n in (45, 56, 57, 60, 61, 63, 64, 65, 66, 68, 69)]),
]

BORROW = [
    ('frames_heroes/elly', '428_0_055.png', 'frames_heroes/elly934', '428_0_057.png', 12, 0),
    ('frames_heroes/elly', '428_0_062.png', 'frames_heroes/elly934', '428_0_058.png', 12, 0),
]

SAME = [
    ('frames_more/b_650887684e', 'npc_000.png', ['npc_001.png', 'npc_002.png', 'npc_003.png']),
]


def gap_of(alpha):
    """The transparent pixels the figure closes all round."""
    clear = alpha == 0
    labels, _ = ndimage.label(clear)
    edge = set(np.unique(np.concatenate([labels[0], labels[-1], labels[:, 0], labels[:, -1]])))
    return clear & ~np.isin(labels, list(edge))


def index_of(folder):
    lines = []
    for line in open(os.path.join(DEV, folder, 'index.txt'), encoding='ascii'):
        fields = line.split()
        if len(fields) >= 7 and not line.startswith('#'):
            lines.append(fields[:7])
    return lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(DEV, 'data', 'frames_fix_2.zip'))
    a = ap.parse_args()
    pictures, index = {}, {}
    for base, fix, names in FIXES:
        base_lines, fix_lines = index_of(base), index_of(fix)
        for name in names:
            boxes = {f[6]: f[2:6] for f in fix_lines if f[1] == name}
            if set(boxes) != {'0', '1'}:
                sys.exit(f'{fix}/{name}: no rectangle for both mirrors ({sorted(boxes)})')
            rgba = load_rgba(os.path.join(DEV, fix, name))
            rgba[rgba[..., 3] == 0] = 0
            digest = content_hash(rgba)
            buffer = io.BytesIO()
            Image.fromarray(rgba, 'RGBA').save(buffer, 'WEBP', **WEBP)
            back = np.array(Image.open(io.BytesIO(buffer.getvalue())).convert('RGBA'))
            if not np.array_equal(back, rgba):
                sys.exit(f'{fix}/{name}: the WebP does not give the picture back')
            pictures[digest] = buffer.getvalue()
            for sig, _, *_, mirror in [f for f in base_lines + fix_lines if f[1] == name]:
                x0, y0, x1, y1 = boxes[mirror]
                index[sig] = f'{sig} p/{digest}.webp {x0} {y0} {x1} {y1} {mirror} 0'
            print(f'{name}: p/{digest}.webp, signatures {sum(1 for f in base_lines + fix_lines if f[1] == name)}')
    for base, name, folder, source, ox, oy in BORROW:
        rgba = load_rgba(os.path.join(DEV, base, name))
        donor = load_rgba(os.path.join(DEV, folder, source))
        ys, xs = np.nonzero(gap_of(rgba[..., 3]))
        rgba[ys, xs] = donor[ys + oy, xs + ox]
        if gap_of(rgba[..., 3]).sum() > 0.05 * len(ys):
            sys.exit(f'{base}/{name}: {source} leaves the gap open')
        rgba[rgba[..., 3] == 0] = 0
        digest = content_hash(rgba)
        buffer = io.BytesIO()
        Image.fromarray(rgba, 'RGBA').save(buffer, 'WEBP', **WEBP)
        pictures[digest] = buffer.getvalue()
        lines = [f for f in index_of(base) if f[1] == name]
        for sig, _, x0, y0, x1, y1, mirror in lines:
            index[sig] = f'{sig} p/{digest}.webp {x0} {y0} {x1} {y1} {mirror} 0'
        print(f'{name} (gap from {source}): p/{digest}.webp, signatures {len(lines)}')
    for folder, source, targets in SAME:
        lines = index_of(folder)
        boxes = {f[6]: f[2:6] for f in lines if f[1] == source}
        if set(boxes) != {'0', '1'}:
            sys.exit(f'{folder}/{source}: no rectangle for both mirrors ({sorted(boxes)})')
        rgba = load_rgba(os.path.join(DEV, folder, source))
        rgba[rgba[..., 3] == 0] = 0
        digest = content_hash(rgba)
        buffer = io.BytesIO()
        Image.fromarray(rgba, 'RGBA').save(buffer, 'WEBP', **WEBP)
        pictures[digest] = buffer.getvalue()
        for sig, name, *_, mirror in [f for f in lines if f[1] in targets]:
            x0, y0, x1, y1 = boxes[mirror]
            index[sig] = f'{sig} p/{digest}.webp {x0} {y0} {x1} {y1} {mirror} 0'
        print(f'{folder}: {", ".join(targets)} shown as {source} (p/{digest}.webp), signatures {sum(1 for f in lines if f[1] in targets)}')
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    partial = a.out + '.partial'
    with zipfile.ZipFile(partial, 'w', zipfile.ZIP_STORED, allowZip64=False) as archive:
        archive.writestr('index.txt', '# signature picture x0 y0 x1 y1 mirror table (tools/frames_fix.py, laid over the pack\'s frames)\n'
                         + '\n'.join(index[s] for s in sorted(index)) + '\n')
        for digest in sorted(pictures):
            archive.writestr(f'p/{digest}.webp', pictures[digest])
    os.replace(partial, a.out)
    print(f'{a.out}: {len(pictures)} pictures, {len(index)} signatures, {os.path.getsize(a.out)} bytes')


if __name__ == '__main__':
    main()
