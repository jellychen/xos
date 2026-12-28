"""Compare every planar DXF path operation against the independent SolidCore process."""

import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess

SEED = 476019


def fixtures(count):
    rng = random.Random(SEED)
    pi = math.pi
    for i in range(count):
        k = i % 50
        x, y = (rng.uniform(-15., 15.) for _ in range(2))
        a, b = (rng.uniform(.01, 10.) for _ in range(2))
        u, v = x + a, y + b
        t = rng.uniform(-pi, pi)
        sweep = rng.uniform(-2*pi, 2*pi)
        arc = ('A', x, y, a, t, sweep)
        line = ('L', x, y, u, v)
        quad = ('Q', x, y, u, y, u, v, rng.choice([.2, .75, 1., 1.1, 2.]))
        cubic = ('C', x, y, u, y, x, v, u, v)
        degree = rng.randint(4, 9)
        bezier = ('B', degree, *(rng.uniform(-5, 5) for _ in range(2*degree+2)))
        closed = rng.getrandbits(1)
        op, style, writer = 'path', 'E', 'I'
        data = [line, arc, quad, cubic, bezier]
        if k < 10:
            n = rng.randint(2, 10)
            vertices = [[rng.uniform(-20, 20), rng.uniform(-20, 20),
                         rng.choice([-1., 0., 1., rng.uniform(-1, 1)])] for _ in range(n)]
            if not closed:
                vertices[-1][2] = 0.
            work = 512*(n-1+closed)+n
            if k == 4:
                work -= 1
            elif k == 5:
                vertices[0][2] = 1.2
            elif k == 6:
                vertices[1][:2] = vertices[0][:2]
                vertices[0][2] = .5
            elif k == 7:
                if closed:
                    vertices[-1][:2] = vertices[0][:2]
                else:
                    vertices[-1][2] = 1.
            elif k == 8:
                vertices[0][2] = 1.e-320
            elif k == 9:
                vertices[0][2] = 1.e-210
            yield ['bounds', closed, style, writer, n, work, *(z for p in vertices for z in p)]
            continue
        if k < 15:
            op = 'piece'
            data = [('A', x, y, a, t, 0.), ('Q', x, y, u, y, u, v, -1.),
                    ('A', x, y, a, t, 7.), bezier, arc][k-10:k-9]
        elif k < 20:
            op = 'admit'
            if k == 15:
                data.append(('A', x, y, -a, t, sweep))
            elif k == 16:
                style = 'X'
            elif k == 17:
                data[2] = ('A', x, y, a, 1.e25, .5)
            elif k == 18:
                data[1] = ('B', 2, x, y, u, v, 0., 0.)
        elif k < 26:
            op = 'exact'
            data = [data[(k-20) % 5] if k < 25 else ('A', x, y, a, 0., math.tau)]
            writer = rng.choice(['I', 'I', 'R', 'F'])
        elif k < 32:
            op = 'match' if i//50 % 2 else 'path'
            closed = 1
            if k <= 27:
                direction = rng.choice([-1, 1])
                n = rng.choice([2, 4, 8])
                data = [('A', x, y, a, direction*j*math.tau/n, direction*math.tau/n) for j in range(n)]
                if k == 27:
                    data[-1] = (*data[-1][:-1], data[-1][-1]*.9999)
            else:
                a, b = rng.randint(5, 100), rng.randint(1, 4)
                x, y = rng.randint(-100, 100), rng.randint(-100, 100)
                corners = [(a, 0), (0, b), (-a, 0), (0, -b)]
                if k == 30:
                    corners.reverse()
                data = [('Q', x+l, y+m, x+l+r, y+m+s, x+r, y+s, math.sqrt(.5))
                        for (l, m), (r, s) in zip(corners, corners[1:]+corners[:1])]
                if k == 29:
                    data[2] = (*data[2][:-1], .707)
                if k == 31:
                    data[1] = (*data[1][:3], data[1][3]+.0001, *data[1][4:])
        elif k < 43:
            style = 'P'
            if k == 32:
                data = [line, ('L', u, v, x, v), ('L', x, v, x, y)]
            elif k == 33:
                data = [arc]
            elif k == 34:
                data = [('A', 0., 0., a, 0., pi)]
            elif k == 35:
                data = [('A', 0., 0., a, t, pi*1.5)]
            elif k == 36:
                data = [quad, line, arc, bezier, cubic]
            elif k == 37:
                data = [line, ('L', u, v, u, v), ('L', u, v, u+.0001, v), ('L', u+.0001, v, x, y)]
                writer = 'R'
            elif k == 38:
                data = [('L', x, y, x+.0001, y), ('L', x+.0001, y, u, v), ('L', u, v, x, y)]
                writer = 'R'
            elif k == 39:
                data = [('A', 1.e10, 1.e10, a, t, sweep)]
            elif k == 40:
                data = [line, ('L', u+1., v, x, y)]
            elif k == 41:
                data = [line, arc]
                writer = 'F'
            else:
                data = [('L', x, y, x, y)]*3
        elif k == 43:
            style = 'A'
        elif k == 44:
            style, data = 'A', [line, arc]
        elif k == 45:
            data = [('A', x, y, a, t*1.e8, sweep)]
        elif k == 46:
            writer = 'R'
            data = [line, ('L', .001, 0., .002, 0.)]
        elif k == 47:
            writer = 'F'
        elif k == 48:
            data = [quad, quad, bezier, arc, line]
        yield [op, closed, style, writer, len(data), *(z for p in data for z in p)]


def partitions():
    """Use exact unequal pieces of x²/225 + y²/400 = 1 and one-ulp perturbations."""
    rng = random.Random(SEED+1)
    for i in range(20000):
        kind = i % 10
        scale = math.ldexp(1., rng.randint(-6, 11))
        x, y = rng.randint(-512, 512)*scale, rng.randint(-512, 512)*scale
        triangle = [(15, 0, 15, 40, math.sqrt(.2)), (-9, 16, -25, 0, .6),
                    (-9, -16, 15, -40, math.sqrt(.2))]
        four = [(9, -16, 25, 0, .6), (9, 16, 0, 25, .8),
                (-9, 16, -25, 0, .6), (-9, -16, 0, -25, .8)]
        pieces = triangle if kind % 2 else four
        offset = rng.randrange(len(pieces))
        pieces = pieces[offset:] + pieces[:offset]
        segs = [('Q', x+a*scale, y+b*scale, x+u*scale, y+v*scale,
                 x+c*scale, y+d*scale, w)
                for (a, b, u, v, w), (c, d, *_) in zip(pieces, pieces[1:]+pieces[:1])]
        if kind in (2, 3):
            segs = [('Q', c, d, u, v, a, b, w) for _, a, b, u, v, c, d, w in reversed(segs)]
        if kind in (4, 5):
            segs[0] = (*segs[0][:-1], math.nextafter(segs[0][-1], 1.))
        if kind == 6:
            segs += segs
        if kind == 7:
            segs[0] = (*segs[0][:3], segs[0][3]+scale*1.e-5, *segs[0][4:])
        if kind == 8:
            segs = [('Q', 3., 0., 3., 2., 0., 2., math.sqrt(.5))]
        if kind == 9:
            segs = [('L', x, y, x+scale, y), ('A', x, y, scale, 0., math.pi*1.75)]
        yield ['match' if kind < 8 else 'path', 1, 'E' if kind != 9 else 'P',
               'I', len(segs), *(z for p in segs for z in p)]


def check_enclosure(row, values):
    """Check extrema of the complete supporting circles using chord normals and distances."""
    fields = row.split()
    coords = list(map(float, fields[6:]))
    x0, y0, x1, y1 = map(float, values.split()[1:])
    if not all(map(math.isfinite, (x0, y0, x1, y1))):
        raise ValueError(('invalid enclosure', row))
    points = list(zip(coords[0::3], coords[1::3], coords[2::3]))
    if any(not (x0 <= x <= x1 and y0 <= y <= y1) for x, y, _ in points):
        raise ValueError(('missing endpoint', row))
    if int(fields[1]):
        points.append(points[0])
    count = 0
    for (x, y, bulge), (u, v, _) in zip(points, points[1:]):
        if not bulge:
            continue
        offset = (1/bulge-bulge)/4
        cx, cy = (x+u)/2 - offset*(v-y), (y+v)/2 + offset*(u-x)
        radius = math.hypot(cx-x, cy-y)
        if not (x0 <= cx-radius and cx+radius <= x1 and y0 <= cy-radius and cy+radius <= y1):
            raise ValueError(('incomplete supporting circle', row, values))
        count += 1
    return count


def compare(local, reference):
    a, b = local.split(), reference.split()
    if len(a) != len(b) or a[0] != b[0] or (a[0] == 'K' and a[1] != b[1]):
        return 'structure', 0.
    if a[0] == 'R':
        return ('same' if a == b else 'refusal'), 0.
    identical, peak = True, 0.
    for left, right in zip(a, b):
        if left == right and left in ('D','K','L','A','O','E','S','P'):
            continue
        try:
            x, y = float(left), float(right)
        except ValueError:
            return 'structure', 0.
        if not math.isfinite(x) or not math.isfinite(y):
            raise ValueError('unexpected nonfinite output')
        identical &= struct.pack('d', x) == struct.pack('d', y)
        peak = max(peak, abs(x-y)/max(1., abs(y)))
    return ('same' if identical else 'within' if peak <= 1.e-10 else 'different'), peak


def timings(args, inputs):
    """Compare call times on parsed paths and verify every timed output."""
    paths = [s for s in inputs if s.startswith('path ')]
    data = ('\n'.join(paths)+'\n').encode()
    results = {}
    measures = {'local': [], 'solidcore': []}
    binaries = [('local', args.local), ('solidcore', args.reference)]
    for trial in range(6):
        for name, binary in binaries[::1 if trial % 2 else -1]:
            p = subprocess.run([binary], input=data, capture_output=True, check=True)
            key, ns = p.stderr.decode().split()
            if key != 'path_ns' or len(p.stdout.splitlines()) != len(paths):
                raise ValueError('incomplete timed replay')
            if trial:
                if p.stdout != results[name]:
                    raise ValueError(('timed output changed', name, trial))
                measures[name].append(int(ns))
            else:
                results[name] = p.stdout
    for left, right in zip(*(data.decode().splitlines() for data in results.values()), strict=True):
        if compare(left, right)[0] != 'same':
            raise ValueError('timing requires identical results')
    per_path = {k: median(times)/len(paths) for k, times in measures.items()}
    return dict(paths=len(paths), warmups=1, total_ns=measures, median_ns_per_path=per_path,
                input_sha256=sha256(data).hexdigest(), ratio=per_path['solidcore']/per_path['local'])


def run(args):
    inputs = [' '.join(map(str, row)) for row in fixtures(args.count)]
    inputs.extend(' '.join(map(str, row)) for row in partitions())
    content = ('\n'.join(inputs)+'\n').encode()

    def execute(binary):
        data = subprocess.run([binary], input=content, stdout=subprocess.PIPE, check=True).stdout
        if data.count(b'\n') != len(inputs):
            raise ValueError('missing output')
        return data

    native = execute(args.local)
    for binary in args.repeat:
        if execute(binary) != native:
            raise ValueError(('non-identical replay', binary))
    original = execute(args.reference)
    groups, examples, maxima = defaultdict(Counter), {}, Counter()
    entities = Counter()
    recognition = Counter()
    circles = 0
    for i, (row, actual, expected) in enumerate(zip(inputs, native.decode().splitlines(),
                                                    original.decode().splitlines()), 1):
        op = row.split()[0]
        status, peak = compare(actual, expected)
        if op == 'bounds' and actual.startswith('D'):
            circles += check_enclosure(row, actual)
        if i > args.count and (i-args.count-1) % 10 < 8:
            regular = (i-args.count-1) % 10 < 4
            recognition['regular' if regular else 'perturbed'] += 1
            if actual.startswith('K 1 E'):
                recognition['matched' if regular else 'false_positive'] += 1
            if regular and actual.startswith('K 1 E'):
                cells = actual.split()
                major_x, major_y, ratio = map(float, cells[5:8])
                if major_x != 0. or major_y == 0. or ratio != .75:
                    raise ValueError(('incorrect ellipse axes', i, actual))
        groups[op][status] += 1
        groups[op]['cases'] += 1
        groups[op]['refused'] += actual.startswith('R')
        maxima[op] = max(maxima[op], peak)
        if actual.startswith('K'):
            entities.update(tag for tag in actual.split()[2:] if tag in ('L','A','O','E','S','P'))
        if status not in ('same', 'within'):
            examples.setdefault(op+'_'+status, [i, row, actual, expected])
    if args.timings and not examples:
        stats = timings(args, inputs)
        args.timings.write_text(json.dumps(stats, sort_keys=True, indent=2)+'\n')
        print(stats)
    return dict(seed=SEED, cases=len(inputs), random_cases=args.count, unequal_partitions=recognition, enclosed_circles=circles, groups=groups, maximum_scaled_error=maxima, entities=entities,
                examples=examples, replays=len(args.repeat), input_sha256=sha256(content).hexdigest(),
                local_sha256=sha256(native).hexdigest(), reference_sha256=sha256(original).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'reference', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--repeat', type=Path, action='append', default=[])
    parser.add_argument('--count', type=int, default=100000)
    parser.add_argument('--strict', action='store_true')
    parser.add_argument('--timings', type=Path)
    args = parser.parse_args()
    report = run(args)
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2)+'\n')
    print(report['groups'], report['maximum_scaled_error'])
    check = report['unequal_partitions']
    if report['examples'] or check.get('false_positive') or check['matched'] != check['regular']:
        raise SystemExit(1)
    if args.strict and any(stats['cases'] != stats['same'] for stats in report['groups'].values()):
        raise SystemExit(1)
