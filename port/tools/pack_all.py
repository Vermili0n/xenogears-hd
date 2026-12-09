"""The release's one zip (08.12.2026): the HD pack's pictures, the whole frames and all the ground in ONE file, read in place
by the game (xeno_pack_zip.h) with no unpacking and no first-run step.

  python tools/pack_all.py --out <new zip> [--pack pack/XenogearsHD_pack.zip] [--frames frames_pack/XenogearsHD_frames.zip]
                           [--battle ground_v2] [--field ground_field_v2] [--world ground_world]
                           [--field-dumps out/whole_frames/field/dumps_v2] [--keep 8] [--workers 2]

LAYOUT (every entry STORED; zip64 as the pack already is):
  pack/<upload>-<palette>.bc7 / .png      the pack's pictures, names and bytes as in the pack zip (copied, not decoded)
  xhd_frames/p/<hash>.webp, xhd_frames/index.txt, xhd_frames/tables.txt
                                          the whole frames: tools/pack_frames.py's archive, entry for entry
  xhd_ground/battle/<stage>/index.txt, sheet_<n>.bc7      the battle stages' ground (ground_v2)
  xhd_ground/field/<map>/index.txt, sheet_<n>.bc7         the field maps' ground (ground_field_v2), each sheet's BC7
                                          blocks farther than --keep pixels from every polygon of its charts zeroed (never
                                          sampled: the game's taps stay inside the polygons) and deflated again as XBC7 is
  xhd_world/<ground>/index.txt, <block>.bc7, xhd_world/aliases.txt        the world map's ground (ground_world)
  No PNG of the ground goes in, nor index.txt.before_unoverlap. The bridge reads names under "xhd_" by their whole name
  (they repeat from folder to folder) and the pack's pictures by their file name, so nothing collides: a pack picture's
  name is "<hex>-<hex>.<ext>" in pack/, and nothing of the pack starts with "xhd_".

The game takes the whole frames and the ground from the pack zip where XENO_WHOLE_FRAMES / XENO_GROUND /
XENO_WORLD_GROUND are not set (FSession::SetPack, FImpl::TakePackParts); set, they rule as before.

Writes <out>.partial and renames it at the end; prints the size of each part. The sources are only read.

Since 09.12.2026 pack/XenogearsHD_pack.zip in the dev tree IS the last one zip (the 1.8 pack beside it and
frames_pack/XenogearsHD_frames.zip were removed to free the disk): as --pack only its pack/ pictures are taken (the entries
under "xhd_" are left out and written anew from --frames and the ground folders), --out must be another file, and the
frames archive is built first by tools/pack_frames.py.
"""
import argparse
import collections
import json
import os
import shutil
import struct
import sys
import time
import zipfile
import zlib
from multiprocessing import Pool

import cv2
import numpy as np

DEV = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def rim_zeroed(job):
    """A field sheet's XBC7 with the BC7 blocks farther than keep pixels from every polygon of its charts zeroed and the
    level-0 data deflated again (flags bit 0 kept); returns (entry name, bytes, blocks, blocks kept)."""
    path, name, charts, keep = job
    data = open(path, 'rb').read()
    width, height = struct.unpack('<II', data[8:16])
    size, flags = struct.unpack('<II', data[24:32])
    raw = zlib.decompress(data[32:]) if flags & 1 else data[32:]
    bw, bh = (width + 3) // 4, (height + 3) // 4
    level = bw * bh * 16
    if flags & 2 or len(raw) != level or not charts:
        return name, data, 0, 0
    mask = np.zeros((height, width), np.uint8)
    for au, av, u0, v0, density, polygons in charts:
        for corners in polygons:
            pts = np.array([[(q[au] - u0) * density, (q[av] - v0) * density] for q in corners], np.float32)
            for tri in [pts[:3]] + ([pts[[1, 3, 2]]] if len(pts) == 4 else []):
                cv2.fillConvexPoly(mask, np.round(tri * 16).astype(np.int32), 1, lineType=cv2.LINE_8, shift=4)
    near = cv2.dilate(mask, np.ones((2 * keep + 1, 2 * keep + 1), np.uint8))
    padded = np.zeros((bh * 4, bw * 4), np.uint8)
    padded[:height, :width] = near
    blocks = padded.reshape(bh, 4, bw, 4).max(axis=(1, 3))
    levels = np.frombuffer(raw, np.uint8).reshape(bh, bw, 16).copy()
    levels[blocks == 0] = 0
    body = zlib.compress(levels.tobytes(), 6) if flags & 1 else levels.tobytes()
    return name, data[:32] + body, int(blocks.size), int(blocks.sum())


def field_jobs(field, dumps, keep):
    """A job per field sheet: its charts (axes, origin, density) and their polygons' corners, from index.txt and the dump."""
    jobs = []
    for folder in sorted(os.listdir(field)):
        index = os.path.join(field, folder, 'index.txt')
        if not os.path.exists(index):
            continue
        polygons = collections.defaultdict(dict)
        dump = os.path.join(dumps, folder, 'ground.jsonl')
        if os.path.exists(dump):
            for line in open(dump):
                p = json.loads(line)
                polygons[(p['shape'], p['slot'], p['bone'])][p['number']] = p['corners']
        by_sheet = collections.defaultdict(list)
        for line in open(index):
            f = line.split()
            if line.startswith('#') or not f:
                continue
            key = (f[0], int(f[1]), int(f[2]))
            corners = [polygons[key][int(n)] for n in f[11].split(',') if int(n) in polygons[key]]
            by_sheet[f[3]].append((int(f[4]), int(f[5]), float(f[6]), float(f[7]), float(f[8]), corners))
        for sheet in sorted(os.listdir(os.path.join(field, folder))):
            if sheet.endswith('.bc7'):
                # A sheet whose charts are all known keeps only their surroundings; one without a dump stays whole.
                charts = by_sheet.get(sheet, []) if os.path.exists(dump) else []
                jobs.append((os.path.join(field, folder, sheet), f'xhd_ground/field/{folder}/{sheet}', charts, keep))
        jobs.append((index, f'xhd_ground/field/{folder}/index.txt', None, keep))
    return jobs


def stored(out, name, data, date=None):
    info = zipfile.ZipInfo(name, date_time=date or time.localtime()[:6])
    info.compress_type = zipfile.ZIP_STORED
    out.writestr(info, data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--pack', default=os.path.join(DEV, 'pack', 'XenogearsHD_pack.zip'))
    ap.add_argument('--frames', default=os.path.join(DEV, 'frames_pack', 'XenogearsHD_frames.zip'))
    ap.add_argument('--battle', default=os.path.join(DEV, 'ground_v2'))
    ap.add_argument('--field', default=os.path.join(DEV, 'ground_field_v2'))
    ap.add_argument('--world', default=os.path.join(DEV, 'ground_world'))
    ap.add_argument('--field-dumps', default=os.path.join(DEV, 'out', 'whole_frames', 'field', 'dumps_v2'))
    ap.add_argument('--keep', type=int, default=8)
    ap.add_argument('--workers', type=int, default=2)
    a = ap.parse_args()
    partial = a.out + '.partial'
    if os.path.abspath(a.out) == os.path.abspath(a.pack):
        sys.exit('--out is the --pack zip itself: give another file')
    if not os.path.exists(a.frames):
        sys.exit(f'{a.frames} is not there: build it with tools/pack_frames.py first')
    need =sum(os.path.getsize(p) for p in (a.pack, a.frames)) + sum(
        os.path.getsize(os.path.join(r, n)) for top in (a.battle, a.field, a.world) for r, _, ns in os.walk(top) for n in ns if not n.endswith('.png'))
    free = shutil.disk_usage(os.path.dirname(os.path.abspath(a.out))).free
    print(f'needs at most {need / 2**30:.2f} GiB, {free / 2**30:.1f} GiB free', flush=True)
    if free < need + (2 << 30):
        sys.exit('not enough free space')
    sizes = collections.Counter()
    began = time.time()
    with zipfile.ZipFile(partial, 'w', zipfile.ZIP_STORED, allowZip64=True) as out:
        # The pack's pictures, as they are (stored entries: their bytes copied).
        with zipfile.ZipFile(a.pack) as pack:
            for info in pack.infolist():
                # A one zip as the source: its own whole frames and ground are not copied, they are written anew below.
                if info.is_dir() or info.filename.startswith('xhd_'):
                    continue
                stored(out, info.filename, pack.read(info), info.date_time)
                sizes['pack'] += info.file_size
        print(f'pack: {sizes["pack"] / 2**30:.2f} GiB, {time.time() - began:.0f} s', flush=True)
        with zipfile.ZipFile(a.frames) as frames:
            for info in frames.infolist():
                if info.is_dir():
                    continue
                stored(out, 'xhd_frames/' + info.filename, frames.read(info), info.date_time)
                sizes['frames'] += info.file_size
        print(f'whole frames: {sizes["frames"] / 2**30:.2f} GiB, {time.time() - began:.0f} s', flush=True)
        for top, prefix, part in ((a.battle, 'xhd_ground/battle', 'battle ground'), (a.world, 'xhd_world', 'world ground')):
            for root, _, names in os.walk(top):
                for name in sorted(names):
                    if name.endswith('.bc7') or name in ('index.txt', 'aliases.txt'):
                        rel = os.path.relpath(os.path.join(root, name), top).replace(os.sep, '/')
                        data = open(os.path.join(root, name), 'rb').read()
                        stored(out, f'{prefix}/{rel}', data)
                        sizes[part] += len(data)
            print(f'{part}: {sizes[part] / 2**30:.2f} GiB, {time.time() - began:.0f} s', flush=True)
        jobs = field_jobs(a.field, a.field_dumps, a.keep)
        blocks = kept = 0
        with Pool(a.workers) as pool:
            sheets = [j for j in jobs if j[2] is not None]
            for done, (name, data, b, k) in enumerate(pool.imap(rim_zeroed, sheets, chunksize=4), 1):
                stored(out, name, data)
                sizes['field ground'] += len(data)
                blocks, kept = blocks + b, kept + k
                if done % 500 == 0:
                    print(f'  field sheets {done}/{len(sheets)}, {time.time() - began:.0f} s', flush=True)
        for path, name, charts, _ in jobs:
            if charts is None:
                data = open(path, 'rb').read()
                stored(out, name, data)
                sizes['field ground'] += len(data)
        loose = sum(os.path.getsize(j[0]) for j in jobs)
        print(f'field ground: {sizes["field ground"] / 2**30:.2f} GiB (loose {loose / 2**30:.2f}); BC7 blocks kept {kept} of {blocks}, '
              f'{time.time() - began:.0f} s', flush=True)
    os.replace(partial, a.out)
    print(f'{a.out}: {os.path.getsize(a.out) / 2**30:.2f} GiB; parts ' + ', '.join(f'{k} {v / 2**30:.2f} GiB' for k, v in sizes.items())
          + f'; {time.time() - began:.0f} s', flush=True)


if __name__ == '__main__':
    main()
