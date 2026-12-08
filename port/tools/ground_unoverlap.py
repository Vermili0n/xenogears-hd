"""Charts already sewn mended without sewing again (08.12.2026): a chart's polygons that overlap each other in the chart's
plane (tools/ground_whole.py's unoverlapped: the doorway's dark inside on the plank wall's plane by Lahan's door) were
painted over one another on one picture, so one of them shows the other's texels. Here every polygon of a chart that
overlaps another of the same chart (by more than OVERLAP of the smaller one's inner area, shared edges aside) is taken
out of the chart's line in index.txt (numbers and their page columns): the bridge then draws it from its page, as
without charts. The rest of the chart is kept as it is. index.txt is kept as index.txt.before_unoverlap the first time.

  python tools/ground_unoverlap.py --ground ground_field_v2 --dumps out/whole_frames/field/dumps_v2 [--dry] [--only map1,...]
  python tools/ground_unoverlap.py --ground ground_v2 --dumps <tour dump folder> [--dry]

Prints a line per folder with polygons taken out, and the totals; --csv writes every one (folder, part, number, chart).
"""
import argparse
import collections
import csv
import json
import os

import cv2
import numpy as np

OVERLAP_SIDE = 512
OVERLAP = 0.02


def masks_of(polygons, au, av):
    pts = [np.array([[q[au], q[av]] for q in p['corners']], float) for p in polygons]
    low = np.min([a.min(axis=0) for a in pts], axis=0)
    high = np.max([a.max(axis=0) for a in pts], axis=0)
    scale = OVERLAP_SIDE / max(float((high - low).max()), 1.0)
    shape = (int((high[1] - low[1]) * scale) + 3, int((high[0] - low[0]) * scale) + 3)
    out = []
    for a in pts:
        mask = np.zeros(shape, np.uint8)
        corners = (a - low) * scale + 1
        for tri in [corners[:3]] + ([corners[[1, 3, 2]]] if len(corners) == 4 else []):
            cv2.fillConvexPoly(mask, np.round(tri * 16).astype(np.int32), 1, shift=4)
        out.append(cv2.erode(mask, np.ones((3, 3), np.uint8)))
    return out


def overlapping(polygons, au, av):
    """The indices of polygons that overlap another of the list in the plane (au, av)."""
    masks = masks_of(polygons, au, av)
    areas = [max(int(m.sum()), 1) for m in masks]
    boxes = [cv2.boundingRect(m) for m in masks]
    hit = set()
    for i in range(len(masks)):
        xi, yi, wi, hi = boxes[i]
        for j in range(i + 1, len(masks)):
            xj, yj, wj, hj = boxes[j]
            if xi >= xj + wj or xj >= xi + wi or yi >= yj + hj or yj >= yi + hi:
                continue
            if int((masks[i] & masks[j]).sum()) > OVERLAP * min(areas[i], areas[j]):
                hit.update((i, j))
    return hit


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--ground', required=True)
    ap.add_argument('--dumps', required=True)
    ap.add_argument('--only')
    ap.add_argument('--dry', action='store_true')
    ap.add_argument('--csv')
    a = ap.parse_args()
    folders = sorted(f for f in os.listdir(a.ground) if os.path.exists(os.path.join(a.ground, f, 'index.txt')))
    if a.only:
        folders = [f for f in folders if f in set(a.only.split(','))]
    rows, total_lines, total_out, folders_hit = [], 0, 0, 0
    for folder in folders:
        index = os.path.join(a.ground, folder, 'index.txt')
        before = index + '.before_unoverlap'
        source = before if os.path.exists(before) else index
        dump = os.path.join(a.dumps, folder, 'ground.jsonl')
        if not os.path.exists(dump):
            print(f'{folder}: no dump, left as it is', flush=True)
            continue
        polygons = collections.defaultdict(dict)
        for line in open(dump):
            p = json.loads(line)
            polygons[(p['shape'], p['slot'], p['bone'])][p['number']] = p
        out_lines, taken = [], 0
        for line in open(source):
            f = line.split()
            if line.startswith('#') or not f:
                out_lines.append(line.rstrip('\n'))
                continue
            total_lines += 1
            key = (f[0], int(f[1]), int(f[2]))
            numbers = [int(n) for n in f[11].split(',')]
            members = [polygons[key].get(n) for n in numbers]
            known = [i for i, p in enumerate(members) if p is not None]
            hit = {known[i] for i in overlapping([members[i] for i in known], int(f[4]), int(f[5]))} if len(known) > 1 else set()
            if not hit:
                out_lines.append(line.rstrip('\n'))
                continue
            keep = [i for i in range(len(numbers)) if i not in hit]
            for i in sorted(hit):
                rows.append((folder, f[0], numbers[i], f[3]))
            taken += len(hit)
            if not keep:
                continue
            f[11] = ','.join(str(numbers[i]) for i in keep)
            if len(f) > 13:
                # Field charts: the pages column and each number's page in it ("which").
                which = f[13].split(',')
                f[13] = ','.join(which[i] for i in keep)
            out_lines.append(' '.join(f))
        if taken:
            folders_hit += 1
            print(f'{folder}: {taken} polygons taken out of their charts', flush=True)
            if not a.dry:
                if not os.path.exists(before):
                    os.replace(index, before)
                with open(index, 'w', encoding='ascii', newline='\n') as file:
                    file.write('\n'.join(out_lines) + '\n')
        total_out += taken
    print(f'{len(folders)} folders, {total_lines} chart lines; {total_out} polygons taken out in {folders_hit} folders{" (dry)" if a.dry else ""}')
    if a.csv:
        with open(a.csv, 'w', newline='') as file:
            csv.writer(file).writerows([('folder', 'part', 'number', 'sheet')] + rows)


if __name__ == '__main__':
    main()
