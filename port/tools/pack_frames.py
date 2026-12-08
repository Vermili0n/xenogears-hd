"""All whole frames in one archive (08.12.2026): the loose folders the bridge reads today (XENO_WHOLE_FRAMES =
frames_heroes;frames;frames_work;frames_more;frames_more_work, about 57 thousand PNGs) packed into one zip, so the game
opens one file instead of tens of thousands, and the release does not grow.

  python tools/pack_frames.py [--out frames_pack/XenogearsHD_frames.zip] [--workers 2]     build
  python tools/pack_frames.py --verify [--out ...] [--workers 2]                            check against the folders

ARCHIVE FORMAT (version 1)
  A plain zip file, every entry STORED (method 0, no compression), no encryption, no zip64 while the file stays below
  4 GiB (the build stops if it would not). Entries:
    p/<hash>.webp   a picture: lossless WebP, RGBA, every transparent pixel (0, 0, 0, 0) (written with WebP "exact" so
                    nothing else appears there; --verify checks it). <hash> is
                    16 lowercase hex digits, the first 8 bytes of SHA-1 over b"<width> <height>\\n" + the RGBA pixels
                    (row by row, 4 bytes a pixel): the same picture from any group is stored once.
    tables.txt      the recolour tables (palette variants), one line a table after '#' comment lines:
                      <id> <n> then n times: <r> <g> <b> <dr> <dg> <db>
                    id >= 1; (r, g, b) a colour of the frame under its first palette (8-bit, c * 255 // 31 of the
                    15-bit colour), (dr, dg, db) the signed shift to the same palette index's colour under the other
                    palette. The order matters (ties, below).
    index.txt       one line a signature after '#' comment lines:
                      <signature> <picture> <x0> <y0> <x1> <y1> <mirror> <table>
                    signature: 16 lowercase hex digits, the bridge's WholeFrameSignature; picture: an entry name
                    (p/<hash>.webp); x0 y0 x1 y1: the picture's rectangle in the sprite's own pixels from its feet as it
                    shows (integers, as tools/whole_frames.py writes them); mirror: 0 or 1 (drawn flipped); table: 0 for
                    the picture as stored, else a tables.txt id: the picture is the stored one recoloured by that table.
                    Every signature appears once: where the folders gave it twice, the first folder in the order above
                    wins, and within a folder the first group folder in the order the file system lists them (as the
                    bridge's FWholeFrames reads them: the first emplace wins).
  Recolour (tools/whole_palettes.py's recolour, integers only), for every pixel of the picture, transparent ones too:
    d_i = (R - r_i)^2 + (G - g_i)^2 + (B - b_i)^2 for each table entry i (R, G, B the pixel's colour);
    i* = the smallest i with the least d_i (the first one on a tie);
    R' = clamp(R + dr_i*, 0, 255), likewise G', B'; alpha unchanged;
    then every pixel whose alpha is 0 becomes (0, 0, 0, 0) (a reader may simply skip the transparent pixels).

What is stored: every picture a winning signature names, once per content. A palette variant (frames_work,
frames_more_work: <stem>_p<k>.png, made by tools/whole_palettes.py from <stem>.png of frames / frames_more) is stored as
its base picture + a table when recolour(base, table) gives the variant exactly (all four channels, transparent pixels
too); the table is computed again by whole_palettes' own rule from the sprite folder (the run() path: pal.json + page.npy
or pages.npz; the run_parts() path: part pictures). A variant that does not come out exactly is stored as a picture.
"""
import argparse
import hashlib
import io
import json
import os
import re
import shutil
import sys
import time
import zipfile
from multiprocessing import Pool

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import whole_compose  # noqa: E402
import whole_frames  # noqa: E402
import whole_palettes  # noqa: E402

DEV = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPRITES = whole_compose.SPRITES
ROOTS = ['frames_heroes', 'frames', 'frames_work', 'frames_more', 'frames_more_work']
VARIANT_BASE = {'frames_work': 'frames', 'frames_more_work': 'frames_more'}
VARIANT = re.compile(r'^(.+)_p(\d+)\.png$')
PICTURE = re.compile(r'^(.+)_(\d{3})\.png$')
WEBP = {'lossless': True, 'exact': True, 'quality': 50, 'method': 4}
LIMIT = 0xFFFFFFFF - (64 << 20)   # no zip64: stop well before 4 GiB
_cache = {}


def recolour(rgba, table):
    """tools/whole_palettes.py's recolour with an explicit table: rgba H x W x 4 uint8, table n x 6 int (r g b dr dg db).
    Integers only; on a tie the first table entry wins (numpy argmin)."""
    c0 = np.asarray(table, np.int32)[:, :3]
    shift = np.asarray(table, np.int32)[:, 3:]
    out = rgba.copy()
    rows = max(1, (1 << 22) // max(1, rgba.shape[1] * len(c0)))   # a band of rows at a time (memory)
    for top in range(0, rgba.shape[0], rows):
        rgb = rgba[top:top + rows, :, :3].astype(np.int32)
        nearest = ((rgb[..., None, :] - c0[None, None, :, :]) ** 2).sum(-1).argmin(-1)
        out[top:top + rows, :, :3] = np.clip(rgb + shift[nearest], 0, 255).astype(np.uint8)
    # A transparent pixel stays (0, 0, 0, 0), as whole_palettes.recolour does since 08.12.2026 20:51.
    out[out[..., 3] == 0] = 0
    return out


def load_rgba(path):
    return np.array(Image.open(path).convert('RGBA'))


def content_hash(rgba):
    h, w = rgba.shape[:2]
    return hashlib.sha1(f'{w} {h}\n'.encode() + np.ascontiguousarray(rgba).tobytes()).hexdigest()[:16]


def merged_index(dev):
    """The bridge's merge of the loose folders: {signature: (root, group, picture, x0, y0, x1, y1, mirror)} in order."""
    out = {}
    for root in ROOTS:
        base = os.path.join(dev, root)
        if not os.path.isdir(base):
            continue
        folders = [('', base)] + [(g, os.path.join(base, g)) for g in os.listdir(base) if os.path.isdir(os.path.join(base, g))]
        for group, folder in folders:
            index = os.path.join(folder, 'index.txt')
            if not os.path.exists(index):
                continue
            for line in open(index, encoding='ascii'):
                fields = line.split()
                if not fields or line.startswith('#') or len(fields) < 7:
                    continue
                sig = fields[0].lower()
                if sig not in out:
                    out[sig] = (root, group, fields[1], int(fields[2]), int(fields[3]), int(fields[4]), int(fields[5]), int(fields[6]))
    return out


def sprite_folders():
    """Each group's sprite folder: the production's meta (whole_palettes.sprite_folders), the redraw campaigns' metas,
    pass4's meta (its frames_more groups carry the prefix p4_)."""
    folders = {}
    metas = [os.path.join(SPRITES, 'ai', 'prod', 'meta.json'), os.path.join(DEV, 'out', 'hero_fill', 'pass4', 'meta.json')]
    redraw = os.path.join(SPRITES, 'ai', 'redraw')
    metas += [os.path.join(redraw, d, 'meta.json') for d in sorted(os.listdir(redraw)) if os.path.exists(os.path.join(redraw, d, 'meta.json'))]
    for path in metas:
        for name, m in json.load(open(path)).items():
            group = name.split('__')[0]
            folders.setdefault(group, set()).add(m['hero_dir'])
            folders.setdefault('p4_' + group, set()).add(m['hero_dir'])
    return {g: next(iter(d)) for g, d in folders.items() if len(d) == 1}


def sprite_data(folder):
    if folder not in _cache:
        sprite = os.path.join(SPRITES, folder)
        layout = json.load(open(os.path.join(sprite, 'layout.json')))
        raws = page = None
        if os.path.exists(os.path.join(sprite, 'pal.json')):
            if os.path.exists(os.path.join(sprite, 'page.npy')):
                page = np.load(os.path.join(sprite, 'page.npy'))
            elif os.path.exists(os.path.join(sprite, 'pages.npz')):
                stored = np.load(os.path.join(sprite, 'pages.npz'))
                page = [stored[f'arr_{i}'] for i in range(len(stored.files))]
            if page is not None:
                raws = json.load(open(os.path.join(sprite, 'pal.json')))['palettes_raw']
        if len(_cache) > 8:
            _cache.clear()
        _cache[folder] = (sprite, layout, raws, page)
    return _cache[folder]


def table_of(folder, setkey, fi, k):
    """The recolour table whole_palettes.py used for frame (setkey, fi) under palette k: n x 6, or None."""
    sprite, layout, raws, page = sprite_data(folder)
    cluts = {p['clut'] for p in layout[setkey]['frames'][fi]}
    if len(cluts) != 1:
        return None
    own = cluts.pop()
    if raws is not None:
        _, indices = whole_palettes.frame_parts(layout, page, raws, setkey, fi, None)
        used = sorted(set(int(v) for index in indices for v in np.unique(index)) - {i for i in range(len(raws[own])) if raws[own][i] == 0})
        first, _ = whole_palettes.colours_of(raws[own])
        other, _ = whole_palettes.colours_of(raws[k])
        c0 = first[used].astype(np.int32)
        return np.hstack([c0, other[used].astype(np.int32) - c0])
    palettes = layout[setkey]['palettes']
    parts = whole_frames.layout_parts(sprite, layout, setkey, fi, {})
    frame_k = [dict(p, clut=k) for p in layout[setkey]['frames'][fi]]
    parts_k = whole_frames.layout_parts(sprite, {setkey: {'palettes': palettes, 'frames': {fi: frame_k}}}, setkey, fi, {})
    c0, shift = whole_palettes.colour_shift(parts, parts_k)
    return None if c0 is None else np.hstack([c0, shift])


def work_variant(job):
    """(variant path, base path, sprite folder, set, frame, palette) -> (variant path, table as a list, or None and why)."""
    path, base, folder, setkey, fi, k = job
    try:
        if folder is None:
            return path, None, 'no sprite folder for the group'
        if not os.path.exists(base):
            return path, None, 'no base picture'
        table = table_of(folder, setkey, fi, k)
        if table is None:
            return path, None, 'no table'
        made, wanted = recolour(load_rgba(base), table), load_rgba(path)
        if made.shape != wanted.shape or not np.array_equal(made, wanted):
            return path, None, 'recolour differs'
        return path, table.tolist(), ''
    except Exception as error:  # noqa: BLE001 (a variant that cannot be made again is stored as a picture)
        return path, None, f'{type(error).__name__}: {error}'[:80]


def work_picture(job):
    """(source path, temporary folder) -> (source path, hash): the picture written once as <hash>.webp."""
    path, temp = job
    rgba = load_rgba(path)
    digest = content_hash(rgba)
    target = os.path.join(temp, digest + '.webp')
    if not os.path.exists(target):
        buffer = io.BytesIO()
        Image.fromarray(rgba, 'RGBA').save(buffer, 'WEBP', **WEBP)
        partial = f'{target}.{os.getpid()}'
        with open(partial, 'wb') as file:
            file.write(buffer.getvalue())
        os.replace(partial, target)
    return path, digest


def build(a):
    began = time.time()
    merged = merged_index(DEV)
    print(f'{len(merged)} signatures from the folders', flush=True)
    folders = sprite_folders()
    # The source files the winning signatures name; the palette variants among them tried as tables.
    sources = sorted({os.path.join(DEV, root, group, picture) for root, group, picture, *_ in merged.values()})
    variants = []
    for root, group, picture, *_ in {(v[0], v[1], v[2]) for v in merged.values()}:
        match = VARIANT.match(picture)
        if root in VARIANT_BASE and match and PICTURE.match(match.group(1) + '.png'):
            stem, k = match.group(1), int(match.group(2))
            setkey, fi = PICTURE.match(stem + '.png').groups()
            variants.append((os.path.join(DEV, root, group, picture), os.path.join(DEV, VARIANT_BASE[root], group, stem + '.png'),
                             folders.get(group), setkey, int(fi), k))
    variants.sort(key=lambda v: (v[2] or '', v[0]))
    tables, reasons = {}, {}
    with Pool(a.workers) as pool:
        for n, (path, table, why) in enumerate(pool.imap(work_variant, variants, chunksize=16), 1):
            if table is not None:
                tables[path] = table
            else:
                reasons[why] = reasons.get(why, 0) + 1
            if n % 2000 == 0:
                print(f'  variants {n}/{len(variants)}: {len(tables)} as tables', flush=True)
    base_of = {v[0]: v[1] for v in variants}
    print(f'{len(variants)} variants: {len(tables)} as tables, stored as pictures {sum(reasons.values())} {reasons}; {time.time() - began:.0f} s', flush=True)
    # Pictures to store: every source not made from a table, and the bases of the tables.
    stored = sorted((set(sources) - set(tables)) | {base_of[p] for p in tables})
    out = os.path.abspath(a.out)
    temp = os.path.join(os.path.dirname(out), 'tmp')
    os.makedirs(temp, exist_ok=True)
    digest_of = {}
    with Pool(a.workers) as pool:
        for n, (path, digest) in enumerate(pool.imap_unordered(work_picture, [(p, temp) for p in stored], chunksize=8), 1):
            digest_of[path] = digest
            if n % 2000 == 0:
                print(f'  pictures {n}/{len(stored)}, {time.time() - began:.0f} s', flush=True)
    unique = sorted(set(digest_of.values()))
    print(f'{len(stored)} pictures to store, {len(unique)} different; {time.time() - began:.0f} s', flush=True)
    # Tables once each, by content.
    table_id, table_lines = {}, []
    for path in sorted(tables):
        key = json.dumps(tables[path])
        if key not in table_id:
            table_id[key] = len(table_id) + 1
            flat = ' '.join(str(v) for row in tables[path] for v in row)
            table_lines.append(f'{table_id[key]} {len(tables[path])} {flat}')
    index_lines = []
    for sig, (root, group, picture, x0, y0, x1, y1, mirror) in merged.items():
        path = os.path.join(DEV, root, group, picture)
        if path in tables:
            entry, tid = digest_of[base_of[path]], table_id[json.dumps(tables[path])]
        else:
            entry, tid = digest_of[path], 0
        index_lines.append(f'{sig} p/{entry}.webp {x0} {y0} {x1} {y1} {mirror} {tid}')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    partial = out + '.partial'
    with zipfile.ZipFile(partial, 'w', zipfile.ZIP_STORED, allowZip64=False) as archive:
        for digest in unique:
            archive.write(os.path.join(temp, digest + '.webp'), f'p/{digest}.webp')
            if archive.fp.tell() > LIMIT:
                raise SystemExit('the archive would pass 4 GiB: zip64 needed, the format says no')
        header = ('# XenogearsHD whole frames, format 1 (tools/pack_frames.py): recolour tables\n'
                  '# <id> <n> then n times <r> <g> <b> <dr> <dg> <db> (first palette colour, shift to the other palette)\n')
        archive.writestr('tables.txt', header + '\n'.join(table_lines) + '\n')
        header = ('# XenogearsHD whole frames, format 1 (tools/pack_frames.py): one line a signature\n'
                  '# <signature> <picture entry> <x0> <y0> <x1> <y1> <mirror> <table id or 0>\n'
                  f'# sources in order: {";".join(ROOTS)} (the first that has a signature wins)\n')
        archive.writestr('index.txt', header + '\n'.join(index_lines) + '\n')
    os.replace(partial, out)
    shutil.rmtree(temp, ignore_errors=True)
    source_bytes = sum(os.path.getsize(p) for p in sources)
    print(f'done: {len(merged)} signatures; source pictures {len(sources)} ({source_bytes / 2**30:.2f} GiB); '
          f'stored {len(unique)} pictures (identical ones folded: {len(stored) - len(unique)}); {len(table_lines)} tables for '
          f'{len(tables)} variants; archive {os.path.getsize(out) / 2**30:.2f} GiB; {time.time() - began:.0f} s')


_zip = {}


def open_zip(path):
    _zip['z'] = zipfile.ZipFile(path)


def work_verify(job):
    """(loose path, entry, table) -> (loose path, all four channels equal everywhere (the colour under alpha 0 too),
    transparent pixels with a colour in the stored picture, transparent pixels with a colour in the picture given)."""
    path, entry, table = job
    stored = np.array(Image.open(io.BytesIO(_zip['z'].read(entry))).convert('RGBA'))
    got = recolour(stored, table) if table else stored
    want = load_rgba(path)
    dirty = lambda rgba: int(((rgba[..., 3] == 0) & (rgba[..., :3] != 0).any(-1)).sum())
    if got.shape != want.shape:
        return path, False, dirty(stored), dirty(got)
    return path, bool(np.array_equal(got, want)), dirty(stored), dirty(got)


def verify(a):
    began = time.time()
    merged = merged_index(DEV)
    archive = zipfile.ZipFile(a.out)
    bad_method = [i.filename for i in archive.infolist() if i.compress_type != zipfile.ZIP_STORED]
    tables = {}
    for line in archive.read('tables.txt').decode('ascii').splitlines():
        if line and not line.startswith('#'):
            v = [int(x) for x in line.split()]
            tables[v[0]] = np.array(v[2:], np.int32).reshape(v[1], 6)
    index = {}
    for line in archive.read('index.txt').decode('ascii').splitlines():
        if line and not line.startswith('#'):
            f = line.split()
            index[f[0]] = (f[1], int(f[2]), int(f[3]), int(f[4]), int(f[5]), int(f[6]), int(f[7]))
    names = set(archive.namelist())
    problems = []
    if set(index) != set(merged):
        problems.append(f'signatures: {len(set(merged) - set(index))} missing, {len(set(index) - set(merged))} extra')
    jobs = {}
    for sig, (root, group, picture, x0, y0, x1, y1, mirror) in merged.items():
        if sig not in index:
            continue
        entry, ex0, ey0, ex1, ey1, emirror, tid = index[sig]
        if (ex0, ey0, ex1, ey1, emirror) != (x0, y0, x1, y1, mirror):
            problems.append(f'{sig}: box or mirror differs')
        if entry not in names or (tid and tid not in tables):
            problems.append(f'{sig}: {entry} or table {tid} not in the archive')
            continue
        path = os.path.join(DEV, root, group, picture)
        jobs[path] = (path, entry, tables[tid].tolist() if tid else None)
    differ, dirty_stored, dirty_given = [], set(), []
    with Pool(a.workers, initializer=open_zip, initargs=(a.out,)) as pool:
        for n, (path, same, stored_dirty, given_dirty) in enumerate(pool.imap_unordered(work_verify, sorted(jobs.values()), chunksize=8), 1):
            if not same:
                differ.append(path)
            if stored_dirty:
                dirty_stored.add(jobs[path][1])
            if given_dirty:
                dirty_given.append(path)
            if n % 5000 == 0:
                print(f'  {n}/{len(jobs)} pictures checked', flush=True)
    print(f'verify: {len(merged)} signatures, {len(jobs)} loose pictures against the archive; entries not STORED: {len(bad_method)}; '
          f'box/mirror/entry problems: {len(problems)}; pictures that differ in any channel of any pixel (the colour under alpha 0 '
          f'included): {len(differ)}; stored pictures with a transparent pixel that has a colour: {len(dirty_stored)}; pictures as '
          f'given (recoloured) with one: {len(dirty_given)}; {time.time() - began:.0f} s')
    for line in (problems + differ + sorted(dirty_stored) + dirty_given)[:20]:
        print('  ', line)
    ok = not bad_method and not problems and not differ and not dirty_stored and not dirty_given
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(DEV, 'frames_pack', 'XenogearsHD_frames.zip'))
    ap.add_argument('--workers', type=int, default=2)
    ap.add_argument('--verify', action='store_true')
    a = ap.parse_args()
    if a.verify:
        sys.exit(verify(a))
    build(a)


if __name__ == '__main__':
    main()
