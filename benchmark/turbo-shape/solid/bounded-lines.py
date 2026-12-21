"""Replay bounded UV rectangles, rays and segments on the actual NVIDIA line solver."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
MODES = ('uv', 'outside', 'ray', 'segment', 'backward', 'endpoint', 'left', 'right',
         'both', 'first', 'second', 'interval', 'tangent', 'overlap', 'trim-edge', 'reverse')
SIDES = ('u-min', 'v-min', 'u-max', 'v-max')
FULL = (0., 0., 1., 1.)
LINE = (0., 0., 0.)
RAY = (0., 0., 1.)


def trial(rng, kind):
    u, v = rng.uniform(.1, .4), rng.uniform(.15, .85)
    z = 2.+8.*u*(1.-u)*v*(1.-v)
    a, b = 4.*u, 4.*(1.-u)
    speed = 10.**rng.uniform(-1., 1.)
    bounds = (u-.05, v-.07, u+.15, v+.06)
    forward = (a, 3.*v, 0., 0., 0., speed)
    across = (0., 3.*v, z, speed, 0., 0.)
    vertical = [(z, u, v)]
    left, right = [(a, u, v)], [(b, 1.-u, v)]
    if kind == 'uv':
        return forward + bounds + LINE, vertical
    if kind == 'outside':
        return forward + (.5, 0., 1., 1.) + LINE, []
    if kind == 'ray':
        return forward + bounds + RAY, vertical
    if kind == 'backward':
        return forward[:5]+(-speed,)+bounds+RAY, []
    if kind == 'segment':
        return forward + bounds + (z-.1, z+.1, 0.), vertical
    if kind == 'endpoint':
        return forward + FULL + (z, z+.5, 0.), vertical
    if kind == 'left':
        return across + (0., 0., .5, 1.) + LINE, left
    if kind == 'right':
        return across + (.5, 0., 1., 1.) + LINE, right
    if kind == 'both':
        return across + FULL + (-1., 5., 0.), left+right
    if kind == 'first':
        return across + FULL + RAY, left
    if kind == 'second':
        return (2.,)+across[1:] + FULL + RAY, [(b-2., 1.-u, v)]
    if kind == 'interval':
        return across + FULL + (2., 4., 0.), right
    if kind == 'tangent':
        return (0., 1.5, 2.5, speed, 0., 0.) + FULL + (1., 3., 0.), [(2., .5, .5)]
    if kind == 'overlap':
        return (0., 0., 2., speed, 0., 0.) + FULL + (a, b, 0.), [(a, u, 0.), (b, 1.-u, 0.)]
    if kind == 'trim-edge':
        return forward + (u, 0., .9, 1.) + LINE, vertical
    return (4., 3.*v, z, -speed, 0., 0.) + FULL + (0., 2., 1.), [(a, 1.-u, v)]


def shifted_edge(rng, side, sign, corner):
    """Clip in signed model distance independently of any surface solver."""
    along_u = side % 2 == 1
    length = 4. if along_u else 3.
    fixed = float(side // 2)
    origin = rng.uniform(-1., length+1.)
    line = ((origin, 3.*fixed, 2., sign, 0., 0.) if along_u else
            (4.*fixed, origin, 2., 0., sign, 0.))
    first, last = sorted((-sign*origin, sign*(length-origin)))
    if corner is None:
        lo, hi = sorted(sign*(rng.uniform(-1., length+1.)-origin) for _ in range(2))
    else:
        extra = rng.uniform(0., 1.2e-5)
        if corner == 0:
            lo, hi = first-extra, first+length*.7
        else:
            lo, hi = first+length*.3, last+extra
    start, end = max(lo, first), min(hi, last)
    expected = []
    if start < end:
        for t in (start, end):
            uv = (origin+t*sign)/length
            expected.append((t, uv, fixed) if along_u else (t, fixed, uv))
    return line+FULL+(lo, hi, 0.), expected


def run(exe, data, size, mode='--bounded-lines'):
    lines = subprocess.check_output([exe, mode], input=data, text=True).splitlines()
    if len(lines) != size:
        raise ValueError((len(lines), size))
    for line in lines:
        nanos, *values = line.split()
        fields = list(map(float, values))
        if len(fields)%7 or not all(map(math.isfinite, fields)):
            raise ValueError(line)
        yield int(nanos), sorted([fields[i:i+7] for i in range(0, len(fields), 7)], key=lambda h: h[1])


def encode(hits):
    return struct.pack('<I', len(hits)) + b''.join(struct.pack('<7d', *h) for h in hits)


def analytic(kind, hits, expected):
    if len(hits) != len(expected):
        return False
    for i, (hit, (t, u, v)) in enumerate(zip(hits, expected)):
        if hit[0] != (i+1 if kind in ('overlap', 'shifted', *SIDES) else 0):
            return False
        if max(abs(hit[1]-t), abs(hit[5]-u), abs(hit[6]-v)) > 1.e-8:
            return False
    return True


def edge_error(hits, expected):
    """Compare XYZ, signed distance and the edge UV position in world units."""
    if len(hits) != len(expected):
        return math.inf
    error = 0.
    for i, (hit, (t, u, v)) in enumerate(zip(hits, expected, strict=True)):
        if hit[0] != i+1:
            return math.inf
        point = (4.*u, 3.*v, 2.)
        x, y = hit[5:]
        image = (4.*x, 3.*y, 2.+8.*x*(1.-x)*y*(1.-y))
        error = max(error, abs(hit[1]-t), math.dist(point, hit[2:5]), math.dist(point, image),
                    math.dist(hit[2:5], image))
    return error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--seed', type=int, default=340512)
    parser.add_argument('--timing', type=Path)
    parser.add_argument('--failures', type=Path, help='write all edge cases above model tolerance')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--shifted', action='store_true', help='partial and reversed overlaps on V minimum')
    mode.add_argument('--perimeter', action='store_true', help='alternate signs on all four edges')
    mode.add_argument('--corners', action='store_true', help='start or end just past a boundary corner')
    parser.add_argument('--by-value', action='store_true', help='exercise the optional result overload')
    parser.add_argument('--strict-shape', action='store_true')
    args = parser.parse_args()
    if args.count < len(MODES):
        parser.error('include all modes')
    native_mode = '--bounded-values' if args.by_value else '--bounded-lines'
    rng = random.Random(args.seed)
    roofs = subprocess.check_output([args.native, '--roof-lines'], text=True).splitlines()
    if len(roofs) != 1024:
        raise ValueError(len(roofs))
    first, second = ('roof-left', 'roof-right')
    clipped = ('segment-left', 'segment-right')
    totals = {k: Counter() for k in (*MODES, first, second, *clipped)}
    if args.shifted:
        totals = {k: Counter() for k in (first, second, *clipped, 'shifted')}
    if args.perimeter or args.corners:
        totals = {k: Counter() for k in (first, second, *clipped, *SIDES)}
    examples = {}
    times = {k: [] for k in totals}
    hashes = {k: hashlib.sha256() for k in ('input', 'native', 'smlib')}
    roof_misses = {first: [], second: [], clipped[0]: [], clipped[1]: []}
    shape_examples = {}
    model_examples = {}
    model_failures = []
    originally_missing = set()
    for offset in range(-4096, args.count, 4096):
        data, checks = [], []
        if offset < 0:
            for i, row in enumerate(roofs):
                fields = row.split()
                if int(fields[0]) != i:
                    raise ValueError(row)
                if int(fields[35]) == 0:
                    originally_missing.add(i)
                data.append('4 '+' '.join(fields[8:35]))
                for name, lo in ((first, 0.), (second, .5), (clipped[0], 0.), (clipped[1], .5)):
                    u = lo+.25
                    width = float(fields[1])
                    region = FULL+(width*lo, width*(lo+.5), 0.) if name in clipped else (
                        (lo, 0., lo+.5, 1.) + LINE)
                    q = tuple(map(float, fields[2:8])) + region
                    data.append(' '.join(map(str, q)))
                    checks.append((i, name, q, [(float(fields[1])*u, u, .5)]))
        else:
            count = min(4096, args.count-offset)
            poles = [(2.*i, 1.5*j, 4. if i == j == 1 else 2.) for j in range(3) for i in range(3)]
            data.append(str(count)+' '+' '.join(str(x) for pole in poles for x in pole))
            for i in range(offset, offset+count):
                if args.perimeter or args.corners or args.shifted:
                    side = 1 if args.shifted else (i//2) % 4
                    name = 'shifted' if args.shifted else SIDES[side]
                    corner = (i//8) % 2 if args.corners else None
                    q, truth = shifted_edge(rng, side, -1. if i%2 else 1., corner)
                else:
                    name = MODES[i%len(MODES)]
                    q, truth = trial(rng, name)
                data.append(' '.join(map(str, q)))
                checks.append((i, name, q, truth))
        raw = '\n'.join(data)+'\n'
        hashes['input'].update(raw.encode())
        for check, a, b in zip(checks, run(args.native, raw, len(checks), native_mode),
                                run(args.smlib, raw, len(checks)), strict=True):
            index, name, q, truth = check
            x, y = a[1], b[1]
            left, right = encode(x), encode(y)
            hashes['native'].update(left)
            hashes['smlib'].update(right)
            stats = totals[name]
            stats['queries'] += 1
            valid_x, valid_y = analytic(name, x, truth), analytic(name, y, truth)
            if (not valid_x or not valid_y) and name not in shape_examples:
                shape_examples[name] = [index, q, truth, x, y]
            if not valid_x:
                stats['native_shape'] += 1
                if name in roof_misses:
                    roof_misses[name].append(index)
            if not valid_y:
                stats['reference_shape'] += 1
            if name in SIDES:
                errors = [edge_error(result, truth) for result in (x, y)]
                for key, error in zip(('native', 'reference'), errors, strict=True):
                    if error > 1.e-5:
                        stats[key+'_model'] += 1
                        model_examples.setdefault(name, [index, q, truth, x, y])
                if args.failures and max(errors) > 1.e-5:
                    model_failures.append(dict(index=index, side=name, query=q, expected=truth,
                                         native=x, smlib=y,
                                         errors=[e if math.isfinite(e) else None for e in errors]))
            if left == right:
                stats['identical'] += 1
                times[name].append((a[0], b[0]))
            else:
                if len(x) != len(y):
                    stats['count_diff'] += 1
                elif any(abs(v-w)>1.e-8 for h, g in zip(x, y) for v, w in zip(h, g)):
                    stats['large_diff'] += 1
                if name not in examples:
                    examples[name] = [index, q, x, y]
    failures = set(roof_misses[first]+roof_misses[second])
    segment_failures = set(roof_misses[clipped[0]]+roof_misses[clipped[1]])
    metrics = sum(totals.values(), Counter())
    report = dict(reference=REFERENCE, seed=args.seed, count=args.count, totals=metrics,
                  by_kind=totals, roof_misses=roof_misses, original_misses=len(originally_missing),
                  recovered_uv=len(originally_missing-failures),
                  recovered_segment=len(originally_missing-segment_failures),
                  examples=examples, shape_examples=shape_examples,
                  sha256={k: v.hexdigest() for k, v in hashes.items()})
    if args.perimeter or args.corners:
        report['model_examples'] = model_examples
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(metrics, roof_misses, 'recovered', report['recovered_segment'])
    if args.failures:
        failed = dict(seed=args.seed, input_sha256=report['sha256']['input'], cases=model_failures)
        args.failures.write_text(json.dumps(failed, allow_nan=False, separators=(',', ':'))+'\n')
    if args.timing:
        timings = {k: dict(samples=len(v), native_ns=median(a for a, b in v),
                           reference_ns=median(b for a, b in v)) for k, v in times.items() if v}
        args.timing.write_text(json.dumps(timings, indent=2)+'\n')
    if segment_failures or (args.strict_shape and (metrics['native_shape'] or metrics['reference_shape'])):
        raise SystemExit('analytic shape mismatch')
    if model_examples:
        raise SystemExit('edge error above model tolerance')
    if metrics['queries'] != metrics['identical']:
        raise SystemExit('bounded line mismatch')


if __name__ == '__main__':
    main()
