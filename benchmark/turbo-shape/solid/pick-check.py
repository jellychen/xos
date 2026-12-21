"""Replay identical box picks in the native, SMLib and SolidCore drivers."""

from concurrent.futures import ThreadPoolExecutor
import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import subprocess


def generate(seed, batches):
    rng = random.Random(seed)
    directions = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (1, 1, 1), (0, -1, 1),
                  (1, 1e-7, 0), (0, 1, 1e-5), (1e-18, 0, 0)]
    for i in range(batches):
        size = 2 ** rng.uniform(-4, 10)
        dims = [size, 2 * size, 3 * size]
        tol = max(.001, math.sqrt(14 * size * size) * .001)
        lines = [(size, rng.choice((.5, 5, 45, 89)), 100)]
        for j in range(100):
            p = [rng.choice((0., x)) for x in dims]
            axes = rng.sample(range(3), 3)
            for a in axes[:j % 4]:
                p[a] = rng.uniform(0., dims[a])
            if j % 5:
                for a in axes[j % 4:]:
                    p[a] += tol * rng.uniform(-1.25, 1.25)
            lines.append((*p, *rng.choice(directions), tol * rng.choice((.5, 1, 2, 10))))
        yield lines


def stream(batches):
    return ''.join(' '.join(map(str, line)) + '\n' for batch in batches for line in batch)


def digest(rows):
    return hashlib.sha256(stream([rows]).encode()).hexdigest()


def run(exe, batches):
    data = stream(batches)
    output = subprocess.run([exe], input=data, capture_output=True, text=True, check=True)
    rows = [list(map(int, line.split())) for line in output.stdout.splitlines()]
    if len(rows) != sum(map(len, batches)):
        raise ValueError('incorrect output length')
    return rows


def geometry(masks, size, point):
    dims = [size, 2 * size, 3 * size]
    tol = max(.001, math.sqrt(14 * size * size) * .001)
    result = 0
    for mask in masks:
        vertices = [i for i in range(8) if mask & (1 << i)]
        distance = []
        for axis, length in enumerate(dims):
            coords = [length if v & (1 << axis) else 0. for v in vertices]
            distance.append(max(0., min(coords) - point[axis], point[axis] - max(coords)))
        result = 2 * result + (math.hypot(*distance) <= tol)
    return result


def compare(args):
    if args.batches < 1 or args.rust_batches < 1:
        raise ValueError("positive batch counts required")
    batches = list(generate(args.seed, args.batches))
    orders = run(args.rust, [[(batch[0][0], 0, 0)] for batch in batches])
    ordered = [[(*batch[0], *order), *batch[1:]] for batch, order in zip(batches, orders, strict=True)]
    local = run(args.local, ordered)
    nv = run(args.nv, batches)
    subset = batches[:args.rust_batches]
    with ThreadPoolExecutor(max_workers=4) as pool:
        chunks = (subset[i:i + 25] for i in range(0, len(subset), 25))
        rust = [row for part in pool.map(lambda chunk: run(args.rust, chunk), chunks) for row in part]
    stats = dict(seed=args.seed, boxes=len(batches), picks=100 * len(batches),
                 rust_picks=100 * min(len(batches), args.rust_batches))
    examples = {}

    def check(name, i, a, b, row):
        key = name + '_differences'
        stats.setdefault(key, 0)
        if a != b:
            stats[key] += (a ^ b).bit_count() if name != 'rust_end' else 1
            examples.setdefault(name, dict(i=i, size=size, row=row, local=a, reference=b))

    rng = random.Random(args.seed + 1)
    cones = []
    for _ in range(4096):
        height = 2 ** rng.uniform(-10, 7)
        degrees = math.degrees(math.atan(height)) * rng.choice((.999, 1.001))
        cones.append([(height, degrees, 0)])
    native_rims, reference_rims = run(args.local, cones), run(args.nv, cones)
    stats.update(cones=len(cones), tangent_rims=0)
    stats['reference'] = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
    stats['solidcraft'] = '2e34587e1c246dbce92b509ae07a7022344798c8'
    stats['sha256'] = {
        'input': hashlib.sha256(stream(ordered + cones).encode()).hexdigest(),
        'native': digest(row[:2] if len(row) == 4 else row for row in local),
        'smlib': digest(nv),
        'native_cones': digest(native_rims),
        'smlib_cones': digest(reference_rims),
        'native_picks': digest(row[:3] for row in local[:len(rust)] if len(row) == 4),
        'rust_picks': digest(row for row in rust if len(row) == 3),
    }
    for j, (batch, a, b) in enumerate(zip(cones, native_rims, reference_rims, strict=True)):
        size, angle, _ = batch[0]
        check('nv_rim', j, a[0], b[0], angle)
        check('analytic_rim', j, a[0], 2 if angle > math.degrees(math.atan(size)) else 0, angle)
        stats['tangent_rims'] += a[0].bit_count()

    stats['native_order_changes'] = 0
    i = 0
    ends = [0, 0, 0]
    for batch in batches:
        size, degrees, _ = batch[0]
        masks = local[i][1:]
        if masks != nv[i][1:] or (i < len(rust) and masks != rust[i][1:]) or len(set(masks)) != 18:
            raise ValueError('topology numbering mismatch')
        check('nv_tangent', i, local[i][0], nv[i][0], degrees)
        i += 1
        for row in batch[1:]:
            face, edge, end, native_end = local[i]
            stats['native_order_changes'] += int(native_end != end)
            ends[0 if end == 0 else 1 if end == 256 else 2] += 1
            if len(nv[i]) != 2 or (i < len(rust) and len(rust[i]) != 3):
                raise ValueError('missing result')
            check('nv_face', i, face, nv[i][0], row)
            check('nv_edge', i, edge, nv[i][1], row)
            if i < len(rust):
                check('rust_face', i, face, rust[i][0], row)
                check('rust_edge', i, edge, rust[i][1], row)
                check('rust_end', i, end, rust[i][2], row)
            check('analytic_face', i, face, geometry(masks[:6], size, row), row)
            check('analytic_edge', i, edge, geometry(masks[6:], size, row), row)
            i += 1

    stats.update(not_edge=ends[0], both=ends[1], face=ends[2], examples=examples)
    args.output.write_text(json.dumps(stats, indent=2) + '\n')
    print(json.dumps(stats, indent=2))
    return bool(examples)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'rust', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=5283)
    parser.add_argument('--batches', type=int, default=1000)
    parser.add_argument('--rust-batches', type=int, default=1000)
    raise SystemExit(compare(parser.parse_args()))
