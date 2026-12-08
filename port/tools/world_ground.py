"""The world map's ground without tile borders, stages 1 and 1.5 (08.12.2026): measured and sewn offline from the bridge's dumps.

The world map's terrain is a torus of blocks (2048 units, 16 x 16 cells of 128); each cell shows one 16 x 16 texel tile
of one of the seven 8-bit terrain pages through one of two palette banks, mirrored or not (its north-west vertex word,
WorldMapDrawing.cpp CellTexels). The pack's page pictures were upscaled as atlases, the tiles each on its own, so where
two tiles meet in the world their drawings do not continue. Here each block is drawn top-down, a cell onto its 64 x 64
pixel square (its tile's whole 16 x 16 texels at 4x; its outer RIM pixels, the atlas neighbours the pack's upscale
bled in, cut off and the rest scaled back to 64 x 64 - RIM_MODE 'stretch'; mirroring them in made kaleidoscope spots in
rock), every tile continued past its edges by its own texels mirrored
within its tile's square, and the lot blended by a Laplacian pyramid (tools/ground_whole.py's pyramids) - across block
borders too: a block is built with an apron of cells from its neighbours, taken through the torus, then cropped.

"Dynamic" cells are not baked: their tile's texels lie in a rectangle the program's tile animations write, or their
tile uses a palette colour the palette animations cycle (the level-0 row of the cell's bank). A static cell next to a
dynamic one is not blended toward it (it has no neighbour there: its own mirrored texels). Fog is not baked.

Pixelated land (stage 1.5): the pack names a picture "<CRC of the upload's texels>-<CRC of the whole palette>"; the
world map's palettes cycle and have two banks, so for many terrain uploads the exact name is not in the pack although
the same texels are, under other palettes. `variants` takes, for every upload of a terrain page/bank the bridge found
no picture for (scene.json's "uploads", "found" 0), the pack's pictures with the same texel CRC, reduces each to the
upload's texels (area mean) and compares it with the VRAM texels through the bank's level-0 palette (the cycling colours
and colour 0 left out; mean absolute difference over R, G, B, 0-255): the nearest within ACCEPT is laid into the page as
the bridge's BuildPage lays a picture, into page<P>_bank<B>_variants.rgba beside the dump's page; the sewing takes
those (the previews' "today" does not). Report: out/world_ground/variants.txt (the nearest candidates' distances; the
uploads with no picture under any palette).

Input: the dumps of the bridge (XENO_WORLD_DUMP, written by bridge/build/Release/world_sweep.exe): one folder per scene
<dumps>/scene<NN>_<ground>/ (scene.json, terrain.bin, page<P>_index.bin, page<P>_bank<B>.rgba, fog_rows.bin, ...; the
layout is documented at FWorldDump in bridge/src/xeno_session.cpp) and <dumps>/entries.txt (which entry went where).
<ground> is the bridge's hash of everything the ground is drawn from (the terrain's words, the used pages' texels, the
two level-0 palettes; the animated rectangles left out): scenes with equal ground have the same <ground>.

  py -3.10 tools/world_ground.py measure
  py -3.10 tools/world_ground.py variants
  py -3.10 tools/world_ground.py sew_all
  py -3.10 tools/world_ground.py sew --scene scene01_<ground> [--blocks r0,c0,rows,cols]
  py -3.10 tools/world_ground.py preview --scene scene01_<ground> --blocks r0,c0,3,3 --name coast
  py -3.10 tools/world_ground.py overview --scene scene01_<ground>
(--dumps defaults to out/world_ground/dump, --pack to pack/XenogearsHD_pack.zip.)

measure writes out/world_ground/measure.txt (and prints it).

Format of the charts (what a drawing side reads; ground_world/ is the root; sew_all writes it all):
  aliases.txt   "<scene> <ground> <stories>": a world map scene number, its ground folder, the story values the dump met
                it at. Scene 1 has three grounds (stories 24-186, 198, 204), so the scene number alone does not name a
                ground: the drawing side computes the ground's hash at the scene's entry as FWorldDump does (or keys
                by scene and story band from this file).
  <ground>/index.txt  a line per block; '#' lines are comments (the first: blocks across and down, the parameters):
                "<row> <column> <picture> <mask> <key>"
     row, column  the block: row = block z (z grows south), column = block x; block number = row * blocks_x + column
                as FWorldMapTerrain numbers it; a world place (whole units) lies in row (z >> 11) mod blocks_z, column
                (x >> 11) mod blocks_x.
     picture    the block's chart, a path under ground_world/ ("<ground>/block_<row>_<column>.png"; a chart equal to one
                of a ground sewn earlier is that one's path), "-" when every cell is dynamic (no chart: drawn as today).
                1024 x 1024 RGB, north up, east right. Cell (r, c) of the block, r = (z >> 7) & 15, c = (x >> 7) & 15,
                is the square x 64c..64c+64, y 64r..64r+64; it holds its tile's whole 16 x 16 texels (tile texel t,
                after the word's mirror bits, at pixels 4t..4t+4): a point (fx, fz) in 0..1 from the cell's north-west
                corner is pixel (64 (c + fx), 64 (r + fz)) - the whole-tile mapping (the PS1 and today's bridge stretch
                texels u0..u0+15 over a cell: 15/16 of this scale).
     mask       the block's dynamic cells, 64 hex digits, 16 groups of 4: group r is cell row r (north first), its
                value's bit c is cell column c (west = bit 0); 1 = dynamic (its tile animates or uses a cycling colour;
                the chart there is only the unblended tile: draw the cell as today).
     key        the hash of what the chart was made from (its looks' pixels over the block and its apron, the
                parameters): equal keys, equal charts.
  Fog is not in the charts: the drawing side applies the triangle's fog level (32 levels, the palette rows' linear mix).

preview writes out/world_ground/preview_<name>.png: the blocks as the bridge shows them today (each cell from the page
picture through the texels the GPU interpolates, u0..u0+15, tiles side by side; no variants) beside the sewn blocks,
at half scale, and preview_<name>_zoom.png: the middle 768 x 768 pixels of the region at full scale, today beside sewn.
overview writes out/world_ground/overview_<scene>.png: the whole scene today at 1/16 (64 px a block) with block numbers.
"""
import argparse
import collections
import hashlib
import json
import math
import os
import sys
import time

import cv2
import numpy as np

from ground_whole import gaussian_pyramid, laplacian_pyramid

# The pyramid's levels: the tone is blended over about 4 * (2 ** LEVELS - 1) pixels about a border, the detail over less.
LEVELS = 4
CELL = 64  # a cell's pixels a side (16 texels at 4x)
TILE = 16  # a tile's texels a side
SCALE = CELL // TILE
REACH = 4 * (2 ** LEVELS - 1)
# A cell's mirrored continuation is needed EXTEND cells past it; the cells blended in one pass lie STRIDE apart; a
# block is built with APRON cells of its neighbours about it.
EXTEND = math.ceil(2 * REACH / CELL)
STRIDE = 2 * EXTEND + 1
APRON = EXTEND + 1
# The pack's page pictures were upscaled as whole atlases, so each tile's outer pixels took in its atlas neighbours (a
# dark line or a foreign colour at every tile border): RIM pixels at each edge are replaced by the tile's own next ones
# mirrored before sewing (tools/tile_atlas.py's BAND rule); 0 keeps them.
RIM = 4
# 'mirror': the rim replaced by the tile's next pixels mirrored; 'stretch': the rim cut off and the rest scaled back to the cell.
RIM_MODE = 'stretch'
OUT = os.path.join('out', 'world_ground')
GROUND = 'ground_world'


def fields(words):
    """A vertex word's fields (WorldMapDrawing.cpp: CellTexels, AddTriangle)."""
    return {
        'page': words >> 8 & 7,
        'bank': words >> 11 & 1,
        'water': words >> 12 & 1,
        'mirror': words >> 13 & 3,
        'column': words >> 16 & 15,
        'row': words >> 20 & 15,
    }


class Scene:
    """One dump folder: the terrain's cells as a torus grid, the pages' indices and pictures, the palettes, the animations."""

    def __init__(self, dumps, name, variants=True):
        self.name = name
        self.variants = variants
        self.folder = os.path.join(dumps, name)
        with open(os.path.join(self.folder, 'scene.json'), encoding='utf-8') as f:
            self.meta = json.load(f)
        bx, bz = self.meta['blocks_x'], self.meta['blocks_z']
        self.blocks_x, self.blocks_z = bx, bz
        words = np.fromfile(os.path.join(self.folder, 'terrain.bin'), '<u4').reshape(bz * bx, 4, 9, 9)
        # Cells: a quadrant's 8 x 8 north-west words; rows by block z, quadrant's south bit, row; columns likewise.
        self.cells = words[:, :, :8, :8].reshape(bz, bx, 2, 2, 8, 8).transpose(0, 2, 4, 1, 3, 5).reshape(bz * 16, bx * 16)
        self.words = words
        f = fields(self.cells)
        # A tile: page, bank, column, row (12 bits); a look: a tile and its mirror bits (14 bits).
        self.tile = (f['page'] | f['bank'] << 3 | f['column'] << 4 | f['row'] << 8).astype(np.int32)
        self.look = (self.tile | f['mirror'] << 12).astype(np.int32)
        self.water = f['water'].astype(bool)
        self.pages = {p['page']: p for p in self.meta['pages']}
        self.indices = {p: np.fromfile(os.path.join(self.folder, f'page{p}_index.bin'), np.uint8).reshape(256, 256) for p in self.pages}
        self.fog = np.fromfile(os.path.join(self.folder, 'fog_rows.bin'), '<u2').reshape(64, 256)
        self._pictures = {}
        # The colours the palette animations cycle, per bank: the columns of their rectangles over the bank's level-0 row.
        self.cycling = {}
        for bank in (0, 1):
            row = self.meta['fog_row'] + bank * self.meta['fog_levels']
            cols = set()
            for rect in self.meta['palette_animations']:
                if rect['y'] <= row < rect['y'] + rect['height']:
                    cols.update(range(rect['x'], rect['x'] + rect['width']))
            self.cycling[bank] = np.array(sorted(c for c in cols if c < 256), np.int32)
        self.tiles = np.unique(self.tile)
        self.dynamic_tile = {int(t): self._tile_dynamic(int(t)) for t in self.tiles}
        lut = np.zeros(1 << 12, bool)
        for t, why in self.dynamic_tile.items():
            lut[t] = bool(why)
        self.dynamic = lut[self.tile]
        # A water cell whose tile is one flat colour (the water's mean, a hard dark square among the waves) beside moving
        # water is dynamic too: the bridge draws it with its moving neighbour's tile (PushWorldChart), so neither is the
        # land blended toward it nor is it baked.
        flat = np.zeros(1 << 12, bool)
        for t in self.tiles:
            index = self.tile_indices(int(t))
            flat[int(t)] = bool((index == index[0, 0]).all())
        moving = self.dynamic & self.water & ~flat[self.tile]
        beside = np.zeros_like(moving)
        for axis, step in ((0, 1), (0, -1), (1, 1), (1, -1)):
            beside |= np.roll(moving, step, axis=axis)
        self.flat_water = self.water & flat[self.tile] & ~self.dynamic & beside
        self.dynamic = self.dynamic | self.flat_water

    def tile_fields(self, tile):
        return tile & 7, tile >> 3 & 1, tile >> 4 & 15, tile >> 8 & 15

    def tile_indices(self, tile):
        page, _, column, row = self.tile_fields(tile)
        return self.indices[page][row * TILE:(row + 1) * TILE, column * TILE:(column + 1) * TILE]

    def tile_animated(self, tile):
        """Whether the tile's texels lie (partly) in a rectangle the tile animations write (VRAM units: 2 texels a unit)."""
        page, _, column, row = self.tile_fields(tile)
        x0, y0 = self.pages[page]['x'] + column * TILE // 2, self.pages[page]['y'] + row * TILE
        x1, y1 = x0 + TILE // 2, y0 + TILE
        return any(r['x'] < x1 and x0 < r['x'] + r['width'] and r['y'] < y1 and y0 < r['y'] + r['height'] for r in self.meta['tile_animations'])

    def tile_cycling(self, tile):
        """Whether the tile uses a colour the palette animations cycle in its bank."""
        _, bank, _, _ = self.tile_fields(tile)
        return bool(np.isin(self.tile_indices(tile), self.cycling[bank]).any()) if len(self.cycling[bank]) else False

    def tile_uses(self, tile, first, last):
        index = self.tile_indices(tile)
        return bool(((index >= first) & (index <= last)).any())

    def _tile_dynamic(self, tile):
        why = ''
        if self.tile_animated(tile):
            why += 'a'
        if self.tile_cycling(tile):
            why += 'c'
        return why

    def picture(self, page, bank):
        """The page through the bank as the sewing takes it: with the variants (page<P>_bank<B>_variants.rgba) when
        variants were found and self.variants is on, else as the bridge shows it today."""
        key = (page, bank, self.variants)
        if key not in self._pictures:
            side = self.pages[page]['banks'][bank]['side']
            path = os.path.join(self.folder, f'page{page}_bank{bank}.rgba')
            laid = os.path.join(self.folder, f'page{page}_bank{bank}_variants.rgba')
            if self.variants and os.path.exists(laid):
                path = laid
            self._pictures[key] = np.fromfile(path, np.uint8).reshape(side, side, 4)[..., :3]
        return self._pictures[key]

    def tile_rect(self, tile):
        page, bank, column, row = self.tile_fields(tile)
        return page, bank, column * TILE, row * TILE

    def uploads_of(self, tile):
        """The uploads (scene.json's page/bank 'uploads') under a tile's texel square."""
        page, bank, u0, v0 = self.tile_rect(tile)
        return [x for x in self.pages[page]['banks'][bank]['uploads']
                if x['u'] < u0 + TILE and u0 < x['u'] + x['width'] and x['v'] < v0 + TILE and v0 < x['v'] + x['height']]

    def hd_tile(self, look):
        """A look's 64 x 64 pixels: its tile's whole 16 x 16 texels from the page picture, mirrored as the word says."""
        page, bank, column, row = self.tile_fields(look & 0xFFF)
        image = self.picture(page, bank)[row * CELL:(row + 1) * CELL, column * CELL:(column + 1) * CELL]
        mirror = look >> 12 & 3
        if mirror & 1:
            image = image[:, ::-1]
        if mirror & 2:
            image = image[::-1]
        return np.ascontiguousarray(image)

    def today_tile(self, look):
        """A look as the bridge draws it now: the page picture between the corners' texels u0..u0+15 (v likewise) over the cell."""
        page, bank, column, row = self.tile_fields(look & 0xFFF)
        image = self.picture(page, bank)[row * CELL:row * CELL + (TILE - 1) * SCALE, column * CELL:column * CELL + (TILE - 1) * SCALE]
        image = cv2.resize(image, (CELL, CELL), interpolation=cv2.INTER_LINEAR)
        mirror = look >> 12 & 3
        if mirror & 1:
            image = image[:, ::-1]
        if mirror & 2:
            image = image[::-1]
        return np.ascontiguousarray(image)

    def tile_digest(self, tile):
        """A tile's content: its texel indices and its bank's level-0 colours at the indices it uses."""
        _, bank, _, _ = self.tile_fields(tile)
        index = self.tile_indices(tile)
        colours = self.fog[bank * self.meta['fog_levels']][np.unique(index)]
        return hashlib.sha1(index.tobytes() + colours.tobytes()).digest()[:8]

    def block(self, row, column, grid):
        return grid[row * 16:(row + 1) * 16, column * 16:(column + 1) * 16]


# A pack picture of an upload under another palette is taken for a page/bank with none when its colours, reduced to
# the upload's texels, lie within ACCEPT (mean absolute difference, 0-255, over R, G and B) of the VRAM's texels through
# the bank's level-0 palette - the cycling colours and colour 0 left out; a fogged or recoloured variant lies far off.
ACCEPT = 12.0
_PACK = {}


def pack_names(pack):
    """The pack zip and its pictures' names by upload CRC."""
    if pack not in _PACK:
        import zipfile
        archive = zipfile.ZipFile(pack)
        by_upload = collections.defaultdict(list)
        for name in archive.namelist():
            base = name.rsplit('/', 1)[-1]
            if base.endswith('.bc7') or base.endswith('.png'):
                upload, _, palette = base.rsplit('.', 1)[0].partition('-')
                by_upload[upload].append((palette, name))
        _PACK[pack] = (archive, by_upload)
    return _PACK[pack]


_DECODED = {}


def decoded(pack, entry):
    if entry not in _DECODED:
        from tile_atlas import read_picture
        _DECODED[entry] = read_picture(pack_names(pack)[0], entry)
    return _DECODED[entry]


def lay(page_rgba, picture, part, per):
    """A picture laid into a page's 1024 x 1024 RGBA as the bridge's BuildPage lays it (xeno_session.cpp)."""
    height, width = picture.shape[:2]
    per_unit = width // max(1, part['units_wide'])
    per_row = height // max(1, part['units_high'])
    if per_unit == 0 or per_row == 0:
        return
    scale_u = per_unit / per
    ys = np.arange(part['height'] * SCALE)
    xs = np.arange(part['width'] * SCALE)
    from_y = np.minimum(height - 1, ((part['from_v'] + (ys + 0.5) / SCALE) * per_row).astype(np.int64))
    from_x = np.minimum(width - 1, ((part['from_u'] + (xs + 0.5) / SCALE) * scale_u).astype(np.int64))
    source = picture[from_y][:, from_x]
    to_y, to_x = part['v'] * SCALE + ys, part['u'] * SCALE + xs
    keep_y, keep_x = to_y < page_rgba.shape[0], to_x < page_rgba.shape[1]
    source = source[keep_y][:, keep_x]
    visible = (source != 0).any(-1)
    out = np.zeros_like(source)
    out[..., :3] = source[..., :3]
    out[..., 3] = 255
    out[~visible] = 0
    page_rgba[np.ix_(to_y[keep_y], to_x[keep_x])] = out


def variant_distance(scene, page, bank, part, picture, per):
    """How far a picture of the upload lies from the scene's texels (ACCEPT), over the part's texels."""
    index = scene.indices[page][part['v']:part['v'] + part['height'], part['u']:part['u'] + part['width']]
    row = scene.fog[bank * scene.meta['fog_levels']]
    colour = row[index].astype(np.int32)
    rgb = np.stack([(colour & 31) * 255 // 31, (colour >> 5 & 31) * 255 // 31, (colour >> 10 & 31) * 255 // 31], -1).astype(np.float32)
    keep = (colour != 0) & ~np.isin(index, scene.cycling[bank])
    if not keep.any():
        return float('inf')
    texels_wide, texels_high = part['units_wide'] * per, part['units_high']
    small = cv2.resize(picture[..., :3].astype(np.float32), (texels_wide, texels_high), interpolation=cv2.INTER_AREA)
    small = small[part['from_v']:part['from_v'] + part['height'], part['from_u']:part['from_u'] + part['width']]
    if small.shape[:2] != index.shape:
        return float('inf')
    return float(np.abs(small - rgb)[keep].mean())


def static_cells_of(scene, page, bank, part):
    """The static cells whose tile lies (partly) on a part of a page through a bank."""
    tiles = [t for t in scene.tiles if not scene.dynamic_tile[int(t)]]
    hit = [int(t) for t in tiles if (int(t) & 7) == page and (int(t) >> 3 & 1) == bank and part in scene.uploads_of(int(t))]
    return int(np.isin(scene.tile, hit).sum()) if hit else 0


def hd_cells(scene, chosen):
    """Static cells whose tile lies wholly on uploads with a picture (found by the bridge, or chosen: (page, bank, upload))."""
    count = 0
    for t in scene.tiles:
        t = int(t)
        if scene.dynamic_tile[t]:
            continue
        page, bank, _, _ = scene.tile_fields(t)
        ups = scene.uploads_of(t)
        if ups and all(x['found'] != '0' * 16 or (page, bank, x['upload'], x['u'], x['v']) in chosen for x in ups):
            count += int((scene.tile == t).sum())
    return count


# The gaps' tiles: each padded by PAD of its own texels mirrored (no atlas neighbour comes in), enlarged 4x, the middle
# kept. 'xbr': xBR 4x (ffmpeg's xbr filter, as xeno_sprites' xbr4 runs it: tools/make_grids.py, ai_redraw.py), all the
# tiles of a page at once on one sheet; 'cubic': bicubic.
PAD = 4
SCALER = 'xbr'


def bare_tile(scene, page, bank, tile, chosen):
    """Whether a tile of a page through a bank lies on an upload that has no picture (found by the bridge or chosen)."""
    u0, v0 = (tile & 15) * TILE, (tile >> 4) * TILE
    ups = [x for x in scene.pages[page]['banks'][bank]['uploads']
           if x['u'] < u0 + TILE and u0 < x['u'] + x['width'] and x['v'] < v0 + TILE and v0 < x['v'] + x['height']]
    return bool(ups) and any(x['found'] == '0' * 16 and (page, bank, x['upload'], x['u'], x['v']) not in chosen for x in ups)


def tile_rgb(scene, page, bank, tile):
    """A tile's texels through its bank's level-0 palette, 16 x 16 RGB (PS1 5-bit colours to 8 bits)."""
    u0, v0 = (tile & 15) * TILE, (tile >> 4) * TILE
    index = scene.indices[page][v0:v0 + TILE, u0:u0 + TILE]
    colour = scene.fog[bank * scene.meta['fog_levels']][index].astype(np.int32)
    return np.stack([(colour & 31) * 255 // 31, (colour >> 5 & 31) * 255 // 31, (colour >> 10 & 31) * 255 // 31], -1).astype(np.uint8)


def xbr4_sheet(rgb, sprites):
    """xBR 4x of an RGB picture: xeno_sprites' own xbr4 (its tools folder, read-only), else the same ffmpeg filter."""
    if sprites:
        sys.path.insert(0, os.path.join(sprites, 'tools'))
        from ai_redraw import xbr4
        colour, _ = xbr4(np.dstack([rgb, np.full(rgb.shape[:2], 255, np.uint8)]))
        return colour
    import subprocess
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        source, made = os.path.join(folder, 'c.png'), os.path.join(folder, 'c4.png')
        cv2.imwrite(source, rgb[..., ::-1])
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', source, '-vf', 'xbr=4', '-pix_fmt', 'rgb24', made], check=True, stdin=subprocess.DEVNULL)
        return cv2.imread(made)[..., ::-1].copy()


def smooth_tiles(scene, page, bank, tiles, page_rgba, scaler, sprites=''):
    """The tiles' texels enlarged smoothly into the page's picture (4x, their own 64 x 64 squares)."""
    side = TILE + 2 * PAD
    padded = [cv2.copyMakeBorder(tile_rgb(scene, page, bank, t), PAD, PAD, PAD, PAD, cv2.BORDER_REFLECT) for t in tiles]
    if scaler == 'xbr':
        columns = 16
        rows = (len(padded) + columns - 1) // columns
        sheet = np.zeros((rows * side, columns * side, 3), np.uint8)
        for k, image in enumerate(padded):
            sheet[(k // columns) * side:(k // columns + 1) * side, (k % columns) * side:(k % columns + 1) * side] = image
        big = xbr4_sheet(sheet, sprites)
        large = [big[(k // columns) * side * SCALE:(k // columns + 1) * side * SCALE, (k % columns) * side * SCALE:(k % columns + 1) * side * SCALE]
                 for k in range(len(padded))]
    else:
        large = [cv2.resize(image, (side * SCALE, side * SCALE), interpolation=cv2.INTER_CUBIC) for image in padded]
    for t, image in zip(tiles, large):
        u0, v0 = (t & 15) * CELL, (t >> 4) * CELL
        page_rgba[v0:v0 + CELL, u0:u0 + CELL, :3] = image[PAD * SCALE:(PAD + TILE) * SCALE, PAD * SCALE:(PAD + TILE) * SCALE]
        page_rgba[v0:v0 + CELL, u0:u0 + CELL, 3] = 255


def variants(args):
    """For every upload of a terrain page/bank the bridge found no picture for: the pack's pictures of the same texels
    under other palettes, the nearest taken (ACCEPT); the pages with them laid in written beside the dump's."""
    report = []
    gaps = collections.defaultdict(lambda: [set(), 0])
    for name in scene_names(args.dumps):
        scene = Scene(args.dumps, name, variants=False)
        _, by_upload = pack_names(args.pack)
        chosen = set()
        report.append(f'{name}:')
        for page, meta in sorted(scene.pages.items()):
            for bank_meta in meta['banks']:
                bank, per = bank_meta['bank'], bank_meta['per']
                page_rgba = None
                for part in bank_meta['uploads']:
                    if part['found'] != '0' * 16:
                        continue
                    cells = static_cells_of(scene, page, bank, part)
                    candidates = by_upload.get(part['upload'], [])
                    if not candidates:
                        gaps[part['upload']][0].add(f'page {page} bank {bank}')
                        gaps[part['upload']][1] += cells
                        report.append(f'  page {page} bank {bank} upload {part["upload"]} at {part["u"]},{part["v"]} {part["width"]}x{part["height"]}: '
                                      f'no picture in the pack under any palette ({cells} static cells)')
                        continue
                    scored = sorted((variant_distance(scene, page, bank, part, decoded(args.pack, entry), per), palette, entry)
                                    for palette, entry in candidates)
                    best = scored[0]
                    taken = best[0] <= ACCEPT
                    listed = ', '.join(f'{p} {d:.1f}' for d, p, _ in scored[:4])
                    report.append(f'  page {page} bank {bank} upload {part["upload"]} at {part["u"]},{part["v"]} {part["width"]}x{part["height"]} '
                                  f'(palette {part["palette"]}, {cells} static cells): {len(scored)} pictures; nearest {listed}'
                                  f'{"" if len(scored) <= 4 else ", ..."} -> {"taken " + best[1] if taken else "none taken"}')
                    if not taken:
                        continue
                    if page_rgba is None:
                        side = bank_meta['side']
                        page_rgba = np.fromfile(os.path.join(scene.folder, bank_meta['file']), np.uint8).reshape(side, side, 4).copy()
                    lay(page_rgba, decoded(args.pack, best[2]), part, per)
                    chosen.add((page, bank, part['upload'], part['u'], part['v']))
                # The tiles still without a picture (a gap of the pack): their texels enlarged smoothly (SCALER) over the
                # 4x nearest texels the page has there.
                if args.scaler != 'none':
                    bare = [t for t in range(256) if bare_tile(scene, page, bank, t, chosen)]
                    if bare:
                        if page_rgba is None:
                            side = bank_meta['side']
                            page_rgba = np.fromfile(os.path.join(scene.folder, bank_meta['file']), np.uint8).reshape(side, side, 4).copy()
                        smooth_tiles(scene, page, bank, bare, page_rgba, args.scaler, args.sprites)
                        report.append(f'  page {page} bank {bank}: {len(bare)} tiles without a picture enlarged by {args.scaler}')
                laid = os.path.join(scene.folder, f'page{page}_bank{bank}_variants.rgba')
                if page_rgba is not None:
                    page_rgba.tofile(laid)
                elif os.path.exists(laid):
                    os.remove(laid)
        static = int((~scene.dynamic).sum())
        report.append(f'  static cells {static}: with HD today {hd_cells(scene, set())}, with the variants {hd_cells(scene, chosen)}')
    report.append('')
    report.append('Uploads with no pack picture under any palette (the pack\'s gaps): ' + ('; '.join(
        f'{u} ({", ".join(sorted(v[0]))}; {v[1]} static cells summed over the dump folders)' for u, v in sorted(gaps.items())) or 'none'))
    text = '\n'.join(report) + '\n'
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, 'variants.txt'), 'w', encoding='utf-8') as f:
        f.write(text)
    print(text)


def scene_names(dumps):
    return sorted(n for n in os.listdir(dumps) if os.path.isfile(os.path.join(dumps, n, 'scene.json')))


def measure(args):
    lines = []
    totals = collections.Counter()
    contents = {}
    scene_blocks = {}
    header = ('scene folder', 'blocks', 'all water', 'all dyn', 'tiles', 'anim', 'cycling', '248-255', 'dyn cells', 'blocks distinct', 'pages')
    rows = []
    for name in scene_names(args.dumps):
        s = Scene(args.dumps, name)
        digests = {int(t): s.tile_digest(int(t)) for t in s.tiles}
        keys = []
        all_water = all_dynamic = 0
        for r in range(s.blocks_z):
            for c in range(s.blocks_x):
                all_water += bool(s.block(r, c, s.water).all())
                all_dynamic += bool(s.block(r, c, s.dynamic).all())
                looks = s.block(r, c, s.look)
                key = hashlib.sha1(b''.join(digests[int(v) & 0xFFF] + bytes([int(v) >> 12]) for v in looks.ravel())).hexdigest()[:16]
                keys.append(key)
                contents.setdefault(key, set()).add(name)
        scene_blocks[name] = set(keys)
        anim = sum('a' in w for w in s.dynamic_tile.values())
        cyc = sum('c' in w for w in s.dynamic_tile.values())
        tail = sum(s.tile_uses(int(t), 248, 255) for t in s.tiles)
        rows.append((name, f'{s.blocks_x}x{s.blocks_z}', all_water, all_dynamic, len(s.tiles), anim, cyc, tail,
                     f'{s.dynamic.mean() * 100:.1f}%', len(set(keys)), ','.join(str(p) for p in sorted(s.pages))))
        totals['blocks'] += s.blocks_x * s.blocks_z
        lines_extra = (f'  {name}: scene {s.meta["scene"]}, group header {s.meta["group_header"]}, entered {json.dumps(s.meta["entered"])}, '
                       f'fog {s.meta["fog_color"]}, palette animations '
                       + '; '.join(f'{r["x"]},{r["y"]} {r["width"]}x{r["height"]}' for r in s.meta['palette_animations'])
                       + ', tile animations ' + '; '.join(f'{r["x"]},{r["y"]} {r["width"]}x{r["height"]}' for r in s.meta['tile_animations'])
                       + f', cycling colours bank 0 {s.cycling[0].tolist()}, bank 1 {s.cycling[1].tolist()}')
        totals.setdefault('notes', [])
        totals['notes'].append(lines_extra)
    widths = [max(len(str(x)) for x in col) for col in zip(header, *rows)]
    lines.append('Per scene (a dump folder; tiles = distinct page/bank/column/row; anim = tiles over a tile animation\'s'
                 ' rectangle; cycling = tiles using a colour the palette animations cycle; 248-255 = tiles using those indices;'
                 ' dyn cells = cells not baked):')
    lines.append('  '.join(str(h).ljust(w) for h, w in zip(header, widths)))
    for r in rows:
        lines.append('  '.join(str(x).ljust(w) for x, w in zip(r, widths)))
    lines.append('')
    lines.extend(totals['notes'])
    lines.append('')
    lines.append(f'Across scenes: {totals["blocks"]} blocks in {len(rows)} dump folders, {len(contents)} distinct by content '
                 '(the cells\' looks, the texels and level-0 colours of their tiles).')
    shared = collections.Counter(len(v) for v in contents.values())
    lines.append('  distinct blocks by the number of dump folders they appear in: '
                 + ', '.join(f'{k}: {v}' for k, v in sorted(shared.items())))
    names = list(scene_blocks)
    # One folder per hash (the others are the same ground under another scene number).
    firsts = list({n.split('_', 1)[1]: n for n in reversed(names)}.values())
    for i, a in enumerate(firsts):
        for b in firsts[i + 1:]:
            common = len(scene_blocks[a] & scene_blocks[b])
            if common:
                lines.append(f'  {a} and {b}: {common} distinct blocks in common ({len(scene_blocks[a])} / {len(scene_blocks[b])})')
    by_hash = collections.defaultdict(list)
    for name in names:
        by_hash[name.split('_', 1)[1]].append(name)
    lines.append('  identical ground (the same dump hash under another scene number): '
                 + '; '.join(' = '.join(v) for v in by_hash.values() if len(v) > 1))
    entries = os.path.join(args.dumps, 'entries.txt')
    if os.path.exists(entries):
        by_folder = collections.defaultdict(list)
        with open(entries, encoding='utf-8') as f:
            for line in f:
                head, _, folder = line.strip().partition(' -> ')
                by_folder[folder].append(head)
        lines.append('')
        lines.append('Entries by dump folder (entries.txt: equal folders = identical ground):')
        for folder in sorted(by_folder):
            parts = collections.Counter(' '.join(h.split()[:4]) for h in by_folder[folder])
            lines.append(f'  {folder}: ' + '; '.join(f'{k} ({v} arrivals)' if v > 1 else k for k, v in sorted(parts.items())))
    text = '\n'.join(lines) + '\n'
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, 'measure.txt'), 'w', encoding='utf-8') as f:
        f.write(text)
    print(text)


class Sewer:
    """A scene's blocks sewn (module docstring)."""

    def __init__(self, scene):
        self.s = scene
        looks = np.unique(scene.look)
        self.look_index = np.zeros(1 << 14, np.int32)
        self.look_index[looks] = np.arange(len(looks))
        # Each look in its four mirrorings (v flipped * 2 + u flipped): its continuation past its edges.
        self.variants = np.zeros((len(looks), 4, CELL, CELL, 3), np.uint8)
        for k, look in enumerate(looks):
            t = scene.hd_tile(int(look)).copy()
            if RIM and RIM_MODE == 'stretch':
                t = cv2.resize(t[RIM:CELL - RIM, RIM:CELL - RIM], (CELL, CELL), interpolation=cv2.INTER_CUBIC)
            elif RIM:
                t[:RIM] = t[2 * RIM - 1:RIM - 1:-1]
                t[-RIM:] = t[-RIM - 1:-2 * RIM - 1:-1]
                t[:, :RIM] = t[:, 2 * RIM - 1:RIM - 1:-1]
                t[:, -RIM:] = t[:, -RIM - 1:-2 * RIM - 1:-1]
            self.variants[k, 0] = t
            self.variants[k, 1] = t[:, ::-1]
            self.variants[k, 2] = t[::-1]
            self.variants[k, 3] = t[::-1, ::-1]
        self.ids = self.look_index[scene.look]

    def canvas_rows(self, first, count, period):
        return (first + np.arange(count)) % period

    def build(self, row, column):
        """A block's picture (1024 x 1024 x 3 uint8) and its 16 x 16 dynamic mask; None for the picture if all are dynamic."""
        s = self.s
        height, width = s.cells.shape
        n = 16 + 2 * APRON
        first_r, first_c = row * 16 - APRON, column * 16 - APRON
        local = np.arange(n)
        dyn = s.dynamic[np.ix_(self.canvas_rows(first_r, n, height), self.canvas_rows(first_c, n, width))]
        block_dyn = dyn[APRON:APRON + 16, APRON:APRON + 16]
        if block_dyn.all():
            return None, block_dyn
        side = n * CELL
        shapes = [(side >> k, side >> k) for k in range(LEVELS + 1)]
        acc = [np.zeros(sh + (3,), np.float32) for sh in shapes]
        wacc = [np.zeros(sh, np.float32) for sh in shapes]
        for a in range(STRIDE):
            owner_r = local + (a - local + EXTEND) % STRIDE - EXTEND
            for b in range(STRIDE):
                owner_c = local + (b - local + EXTEND) % STRIDE - EXTEND
                own = (owner_r == local)[:, None] & (owner_c == local)[None, :] & ~dyn
                if not own.any():
                    continue
                ids = self.ids[np.ix_((first_r + owner_r) % height, (first_c + owner_c) % width)]
                flip = (((local - owner_r) & 1) * 2)[:, None] + ((local - owner_c) & 1)[None, :]
                image = self.variants[ids, flip].transpose(0, 2, 1, 3, 4).reshape(side, side, 3).astype(np.float32)
                mask = np.repeat(np.repeat(own.astype(np.float32), CELL, 0), CELL, 1)
                lap = laplacian_pyramid(image, LEVELS)
                gm = gaussian_pyramid(mask, LEVELS)
                for k in range(LEVELS + 1):
                    acc[k] += lap[k] * gm[k][..., None]
                    wacc[k] += gm[k]
        blended = [acc[k] / np.maximum(wacc[k], 1e-6)[..., None] for k in range(LEVELS + 1)]
        out = blended[-1]
        for k in range(LEVELS - 1, -1, -1):
            out = cv2.pyrUp(out, dstsize=(shapes[k][1], shapes[k][0])) + blended[k]
        out = out[APRON * CELL:(APRON + 16) * CELL, APRON * CELL:(APRON + 16) * CELL]
        out = np.clip(out + 0.5, 0, 255).astype(np.uint8)
        # Dynamic cells: their tile as the page has it (the bridge draws them as today; the mask says so).
        ids = s.look[row * 16:(row + 1) * 16, column * 16:(column + 1) * 16]
        for r, c in zip(*np.nonzero(block_dyn)):
            out[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL] = self.variants[self.look_index[ids[r, c]], 0]
        return out, block_dyn

    def key(self, row, column):
        """What a block's picture depends on: the pixels of its cells' and its apron's looks as sewn (after RIM) and which
        of them are dynamic - equal in two grounds, the picture is the same and is written once."""
        s = self.s
        if not hasattr(self, 'digests'):
            self.digests = [hashlib.sha1(self.variants[k, 0].tobytes()).digest()[:8] for k in range(len(self.variants))]
        height, width = s.cells.shape
        n = 16 + 2 * APRON
        window = np.ix_(self.canvas_rows(row * 16 - APRON, n, height), self.canvas_rows(column * 16 - APRON, n, width))
        ids = self.ids[window].ravel()
        dyn = s.dynamic[window].ravel()
        digest = hashlib.sha1()
        for k, d in zip(ids.tolist(), dyn.tolist()):
            digest.update(self.digests[k])
            digest.update(b'd' if d else b's')
        digest.update(f'{LEVELS} {RIM} {RIM_MODE} {APRON}'.encode())
        return digest.hexdigest()[:16]


def mask_hex(mask):
    return ''.join(f'{int(sum(1 << c for c in range(16) if mask[r, c])):04x}' for r in range(16))


def blocks_of(arg, scene):
    if not arg:
        return [(r, c) for r in range(scene.blocks_z) for c in range(scene.blocks_x)]
    r0, c0, h, w = map(int, arg.split(','))
    return [((r0 + r) % scene.blocks_z, (c0 + c) % scene.blocks_x) for r in range(h) for c in range(w)]


def ground_of(scene_name):
    """A dump folder's ground: the hash the bridge names its dump by (scene<NN>_<hash>)."""
    return scene_name.split('_', 1)[1]


def read_index(path):
    lines = {}
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            for line in f:
                if line.strip() and not line.startswith('#'):
                    r, c, picture, mask, key = line.split()
                    lines[(int(r), int(c))] = (picture, mask, key)
    return lines


def known_pictures():
    """Every block picture written so far, by its key (all grounds' index.txt): a picture is written once."""
    known = {}
    if os.path.isdir(GROUND):
        for ground in sorted(os.listdir(GROUND)):
            for picture, _, key in read_index(os.path.join(GROUND, ground, 'index.txt')).values():
                if picture != '-':
                    known.setdefault(key, picture)
    return known


def sew_ground(dumps, scene_name, blocks='', known=None):
    """One ground's blocks into ground_world/<ground>/ (module docstring); pictures of other grounds reused by key."""
    s = Scene(dumps, scene_name)
    sewer = Sewer(s)
    ground = ground_of(scene_name)
    folder = os.path.join(GROUND, ground)
    os.makedirs(folder, exist_ok=True)
    index_path = os.path.join(folder, 'index.txt')
    lines = read_index(index_path)
    known = known_pictures() if known is None else known
    started = time.time()
    built = reused = empty = 0
    todo = blocks_of(blocks, s)
    for n, (r, c) in enumerate(todo):
        key = sewer.key(r, c)
        mask = s.block(r, c, s.dynamic)
        if mask.all():
            picture = '-'
            empty += 1
        elif key in known:
            picture = known[key]
            reused += 1
        else:
            image, mask = sewer.build(r, c)
            picture = f'{ground}/block_{r:02d}_{c:02d}.png'
            cv2.imwrite(os.path.join(GROUND, picture), image[..., ::-1], [cv2.IMWRITE_PNG_COMPRESSION, 6])
            known[key] = picture
            built += 1
        lines[(r, c)] = (picture, mask_hex(mask), key)
        if (n + 1) % 32 == 0:
            print(f'  {ground}: {n + 1}/{len(todo)} blocks, {time.time() - started:.0f} s', flush=True)
    with open(index_path, 'w', encoding='utf-8') as f:
        f.write(f'# ground {ground} (dump {scene_name}): {s.blocks_x} x {s.blocks_z} blocks; levels {LEVELS}, cell {CELL} px, rim {RIM} px {RIM_MODE}, '
                f'apron {APRON} cells; row column picture mask key (tools/world_ground.py)\n')
        for (r, c) in sorted(lines):
            f.write(f'{r} {c} {" ".join(lines[(r, c)])}\n')
    size = sum(os.path.getsize(os.path.join(folder, x)) for x in os.listdir(folder) if x.endswith('.png'))
    seconds = time.time() - started
    print(f'{ground} ({scene_name}): {len(todo)} blocks: {built} pictures built, {reused} equal to one already written, {empty} all dynamic; '
          f'{seconds:.0f} s; its folder {size / 1e6:.0f} MB in {sum(1 for x in os.listdir(folder) if x.endswith(".png"))} pictures', flush=True)
    return built, reused, empty, seconds, size


def sew(args):
    sew_ground(args.dumps, args.scene, args.blocks)


def sew_all(args):
    """Every distinct ground of the dumps sewn once, and ground_world/aliases.txt written (module docstring)."""
    names = scene_names(args.dumps)
    grounds = {}
    for name in names:
        grounds.setdefault(ground_of(name), name)
    entries = collections.defaultdict(set)
    path = os.path.join(args.dumps, 'entries.txt')
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            for line in f:
                head, _, folder = line.strip().partition(' -> ')
                words = head.split()
                entries[folder].add(f'story{words[1]}')
    os.makedirs(GROUND, exist_ok=True)
    with open(os.path.join(GROUND, 'aliases.txt'), 'w', encoding='utf-8') as f:
        f.write('# scene ground stories (tools/world_ground.py): the world map scene, its ground folder, the story values it was dumped at\n')
        for name in names:
            meta = json.load(open(os.path.join(args.dumps, name, 'scene.json'), encoding='utf-8'))
            f.write(f'{meta["scene"]} {ground_of(name)} {",".join(sorted(entries[name], key=lambda x: int(x[5:]))) or "-"}\n')
    known = known_pictures()
    total = [0, 0, 0, 0.0]
    for ground, name in sorted(grounds.items()):
        built, reused, empty, seconds, _ = sew_ground(args.dumps, name, known=known)
        for i, v in enumerate((built, reused, empty, seconds)):
            total[i] += v
    size = sum(os.path.getsize(os.path.join(root, x)) for root, _, files in os.walk(GROUND) for x in files if x.endswith('.png'))
    count = sum(1 for _, _, files in os.walk(GROUND) for x in files if x.endswith('.png'))
    print(f'all: {len(grounds)} grounds, {total[0]} pictures built, {total[1]} blocks reusing one, {total[2]} all dynamic; {total[3]:.0f} s; '
          f'{GROUND} {size / 1e6:.0f} MB in {count} pictures')


def today_region(s, cells_r, cells_c):
    cache = {}
    out = np.zeros((len(cells_r) * CELL, len(cells_c) * CELL, 3), np.uint8)
    for i, r in enumerate(cells_r):
        for j, c in enumerate(cells_c):
            look = int(s.look[r, c])
            if look not in cache:
                cache[look] = s.today_tile(look)
            out[i * CELL:(i + 1) * CELL, j * CELL:(j + 1) * CELL] = cache[look]
    return out


def preview(args):
    s = Scene(args.dumps, args.scene)
    bridge = Scene(args.dumps, args.scene, variants=False)
    r0, c0, h, w = map(int, args.blocks.split(','))
    height, width = s.cells.shape
    cells_r = [(r0 * 16 + k) % height for k in range(h * 16)]
    cells_c = [(c0 * 16 + k) % width for k in range(w * 16)]
    today = today_region(bridge, cells_r, cells_c)
    sewn = np.zeros_like(today)
    index = {k: v[0] for k, v in read_index(os.path.join(GROUND, ground_of(args.scene), 'index.txt')).items()}
    sewer = None
    for i in range(h):
        for j in range(w):
            r, c = (r0 + i) % s.blocks_z, (c0 + j) % s.blocks_x
            picture = index.get((r, c))
            if picture and picture != '-':
                image = cv2.imread(os.path.join(GROUND, picture))[..., ::-1]
            else:
                sewer = sewer or Sewer(s)
                image, _ = sewer.build(r, c)
                if image is None:
                    image = today[i * 1024:(i + 1) * 1024, j * 1024:(j + 1) * 1024]
            sewn[i * 1024:(i + 1) * 1024, j * 1024:(j + 1) * 1024] = image
    half = lambda x: cv2.resize(x, (x.shape[1] // 2, x.shape[0] // 2), interpolation=cv2.INTER_AREA)
    gap = np.full((today.shape[0] // 2, 16, 3), 255, np.uint8)
    os.makedirs(OUT, exist_ok=True)
    cv2.imwrite(os.path.join(OUT, f'preview_{args.name}.png'), np.hstack([half(today), gap, half(sewn)])[..., ::-1])
    cy, cx = today.shape[0] // 2, today.shape[1] // 2
    z = 384
    zoom = [x[cy - z:cy + z, cx - z:cx + z] for x in (today, sewn)]
    cv2.imwrite(os.path.join(OUT, f'preview_{args.name}_zoom.png'), np.hstack([zoom[0], np.full((2 * z, 16, 3), 255, np.uint8), zoom[1]])[..., ::-1])
    print(f'wrote {OUT}/preview_{args.name}.png and _zoom.png (blocks rows {r0}..{r0 + h - 1}, columns {c0}..{c0 + w - 1})')


def overview(args):
    s = Scene(args.dumps, args.scene, variants=False)
    small = 4  # pixels a cell
    cache = {}
    out = np.zeros((s.cells.shape[0] * small, s.cells.shape[1] * small, 3), np.uint8)
    for r in range(s.cells.shape[0]):
        for c in range(s.cells.shape[1]):
            look = int(s.look[r, c])
            if look not in cache:
                cache[look] = cv2.resize(s.today_tile(look), (small, small), interpolation=cv2.INTER_AREA)
            out[r * small:(r + 1) * small, c * small:(c + 1) * small] = cache[look]
    for r in range(s.blocks_z):
        for c in range(s.blocks_x):
            y, x = r * 16 * small, c * 16 * small
            cv2.rectangle(out, (x, y), (x + 16 * small - 1, y + 16 * small - 1), (255, 255, 255), 1)
            cv2.putText(out, f'{r},{c}', (x + 3, y + 12), cv2.FONT_HERSHEY_SIMPLEX, 0.35, (255, 255, 0), 1, cv2.LINE_AA)
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, f'overview_{args.scene}.png')
    cv2.imwrite(path, out[..., ::-1])
    print('wrote', path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('command', choices=['measure', 'variants', 'sew', 'sew_all', 'preview', 'overview'])
    ap.add_argument('--pack', default=os.path.join('pack', 'XenogearsHD_pack.zip'))
    ap.add_argument('--scaler', default=SCALER, choices=['xbr', 'cubic', 'none'], help='variants: how the gaps\' tiles are enlarged')
    ap.add_argument('--sprites', default='', help='variants: the xeno_sprites folder, whose tools/ai_redraw.py xbr4 is used (else ffmpeg directly)')
    ap.add_argument('--dumps', default=os.path.join(OUT, 'dump'))
    ap.add_argument('--scene', help='a dump folder name (scene<NN>_<hash>)')
    ap.add_argument('--blocks', default='', help='row,column,rows,columns of blocks (the torus wraps)')
    ap.add_argument('--name', default='region')
    args = ap.parse_args()
    if args.command not in ('measure', 'variants', 'sew_all') and not args.scene:
        ap.error('--scene is needed')
    {'measure': measure, 'variants': variants, 'sew': sew, 'sew_all': sew_all, 'preview': preview, 'overview': overview}[args.command](args)
    return 0


if __name__ == '__main__':
    sys.exit(main())
