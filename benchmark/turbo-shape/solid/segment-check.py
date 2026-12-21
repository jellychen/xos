"""Compare finite and unbounded line operations with the NVIDIA utility functions."""

import argparse
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import random
from struct import Struct
import subprocess


QUERY = Struct('<13d')
ANSWER = Struct('<12d')


def generate(seed, count):
    rng = random.Random(seed)
    for i in range(count):
        scale = 2 ** rng.uniform(-8, 14)
        shift = 1.e8 if i % 7 == 0 else scale
        tol = scale * 10 ** rng.uniform(-9, -3)
        point = [rng.uniform(-shift, shift) for _ in range(3)]
        u, v = [[scale * rng.uniform(-1., 1.) for _ in range(3)] for _ in range(2)]
        kind = i % 12
        if kind == 1:
            v = u
        if kind == 2:
            v = [-x for x in u]
        if kind == 3:
            v = [x + 1.e-12 * y for x, y in zip(u, v)]
        if kind == 4:
            u = [0.] * 3
        if kind == 5:
            v = [0.] * 3
        if kind == 6:
            v = [x * 1.e-12 for x in v]
        if kind == 7:
            v = [u[1], -u[0], 0.]
        s, t = rng.random(), rng.random()
        if kind == 8:
            s = t = 0.
        if kind == 9:
            t = 1.
        if kind == 10:
            s = -1.
        gap = rng.uniform(-2., 2.) * tol if kind in (0, 3, 4, 5, 7) else 0.
        a = [x - s * y for x, y in zip(point, u)]
        b = [x + y for x, y in zip(a, u)]
        c = [x - t * y + gap for x, y in zip(point, v)]
        d = [x + y for x, y in zip(c, v)]
        yield QUERY.pack(*a, *b, *c, *d, tol)


def compare(args):
    data = b''.join(generate(args.seed, args.count))
    local, reference = [subprocess.check_output([app], input=data) for app in (args.local, args.nv)]
    if len(local) != len(reference) or len(local) != args.count * ANSWER.size:
        raise ValueError('missing segment output')
    counts = Counter()
    errors = Counter()
    examples = {}
    for i in range(args.count):
        j = i * ANSWER.size
        a, b = local[j:j + ANSWER.size], reference[j:j + ANSWER.size]
        counts[int(ANSWER.unpack(b)[5])] += 1
        if a != b:
            for name, lo, hi in [('plane', 0, 16), ('lines', 16, 40), ('segments', 40, 96)]:
                if a[lo:hi] != b[lo:hi]:
                    errors[name] += 1
                    examples.setdefault(name, [i, QUERY.unpack_from(data, i * QUERY.size),
                                               ANSWER.unpack(a), ANSWER.unpack(b)])
    report = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, count=args.count, contacts=counts, differences=errors,
                  examples=examples, sha256={k: sha256(v).hexdigest() for k, v in
                                            [('input', data), ('native', local), ('smlib', reference)]})
    args.output.write_text(json.dumps(report, indent=2) + '\n')
    print(args.count, counts, errors)
    return local != reference


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=358123)
    parser.add_argument('--count', type=int, default=100000)
    raise SystemExit(compare(parser.parse_args()))
