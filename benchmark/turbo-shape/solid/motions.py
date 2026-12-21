"""Check moving tools against independent swept areas, volumes and first moments."""

import argparse
from collections import Counter
import json
from math import cos, hypot, isfinite, pi, sin
from pathlib import Path
import random
import subprocess

from helices import QUAD, errors

NAMES = ('box', 'tangent', 'axial', 'drum', 'slot', 'plunge', 'orbit', 'screw')
SEED = 334761


def cases(count):
    rng = random.Random(SEED)
    for index in range(count):
        kind = index % len(NAMES)
        x, y, z = (rng.randint(4, 72)/8 for _ in range(3))
        u, v, w = (rng.choice([-1, 1])*rng.randint(4, 60)/8 for _ in range(3))
        if kind in (1, 2, 4):
            w = 0.
        if kind in (2, 5, 7):
            v = 0.
        if kind == 5:
            u = 0.
        if kind < 3:
            # Every pair of generators contributes two boundary parallelograms.
            area = 2*(x*y+y*z+z*x+x*hypot(v, w)+y*hypot(u, w)+z*hypot(u, v))
            vol = x*y*z+x*y*abs(w)+x*z*abs(v)+y*z*abs(u)
            centre = ((x+u)/2, (y+v)/2, (z+w)/2)
        elif kind == 6:
            y += 2*x
            u, v, w = rng.randint(8, 196)/64, 0., 0.
            section = pi*x*x+2*x*y*u
            area = 2*section+2*z*(pi*x+y*u)
            vol = section*z
            # Annular sector and two outward half disks in the bisecting frame.
            s, c = sin(u/2), cos(u/2)
            moment = 2*s*((y+x)**3-(y-x)**3)/3+pi*x*x*y*c-4*s*x**3/3
            centre = (moment*c/section, moment*s/section, z/2)
        else:
            if kind == 7:
                u = rng.randint(1, 160)/8
            d = hypot(u, v) if kind != 7 else 0.
            vol = pi*x*x*(z+abs(w))+2*x*z*d
            rim = 2*pi*abs(w) if not d else 4*d
            if w and d:
                rim = 2*pi*sum(weight*hypot(w, d*cos(.5*pi*(k+t)/16))/16
                               for k in range(16) for t, weight in QUAD)
            area = 2*pi*x*(x+z)+2*z*d+x*rim
            centre = (0. if kind == 7 else u/2, v/2, (z+w)/2)
        yield ' '.join(map(str, (index+1, kind, x, y, z, u, v, w))), (area, vol, *centre)


def run(args):
    data = list(cases(args.count))
    text = ''.join(row+'\n' for row, _ in data)
    if args.inputs:
        args.inputs.write_text(text)
    report = dict(seed=SEED, operations=args.count, counts=Counter(), failures=Counter(),
                  metrics=['relative_area', 'relative_volume', 'absolute_centroid'],
                  maximum_error={}, topology_differences=Counter(), witnesses=[])
    local = {}
    for name, exe in [('cpp', args.local), ('rust', args.reference)]:
        if exe == '-':
            continue
        run = subprocess.run([exe, '--motion-trial'], input=text, capture_output=True, text=True,
                             timeout=1800, check=True)
        lines = run.stdout.splitlines()
        if len(lines) != len(data):
            raise RuntimeError((len(lines), run.stderr[-400:]))
        for index, ((row, ideal), line) in enumerate(zip(data, lines), 1):
            family = NAMES[int(row.split()[1])]
            fields = line.split()
            if int(fields[0]) != index:
                raise RuntimeError(line)
            key = name+'/'+family
            report['counts'][key] += 1
            if len(fields) != 9:
                issue = fields[1]
            else:
                values = list(map(float, fields[4:]))
                if not all(map(isfinite, values)):
                    raise RuntimeError(line)
                diff = errors(values, ideal)
                peaks = report['maximum_error']
                peaks[key] = list(map(max, peaks.get(key, [0.]*3), diff))
                issue = 'measure' if max(diff) > 1e-7 else None
                if name == 'cpp':
                    local[index] = (fields[1:4], values)
                elif index in local:
                    topology, other = local[index]
                    if topology != fields[1:4]:
                        report['topology_differences'][family] += 1
                    pair = errors(values, other)
                    pair_key = 'pair/'+family
                    peaks[pair_key] = list(map(max, peaks.get(pair_key, [0.]*3), pair))
                    if max(pair) > 1e-7:
                        issue = 'pair'
            if issue:
                tag = key+'/'+issue
                report['failures'][tag] += 1
                if report['failures'][tag] <= 2:
                    report['witnesses'].append((tag, row, ideal, line))
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(args.count, report['failures'], report['topology_differences'])
    if report['failures']:
        raise SystemExit(1)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--count', type=int, default=128)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('use a positive count')
    run(args)
