"""Compare direct periodic candidates and their packed meshes with NVIDIA SMLib cylinder edits."""

from collections import Counter
from hashlib import sha256
from math import dist, isfinite
from pathlib import Path
from statistics import median
import argparse
import json
import struct

import blends
import operations
import rails


def decode(line, local):
    fields = line.split()
    key, nv, ne, nf = map(int, fields[:4])
    if nv not in (3, 4) or ne != 2*nv-1 or nf != nv+1:
        raise ValueError(('invalid periodic counts', key))
    n = 9+3*nv+4*ne+nf
    if len(fields) != n+ne+40*2*ne+2*local:
        raise ValueError(('truncated shell', key))
    points, graph = operations.turn_graph(fields[1:n], 8)
    values = list(map(float, fields))
    if not all(map(isfinite, values)):
        raise ValueError(('nonfinite', key))
    order = sorted(range(nv), key=lambda i: values[11+3*i])
    data = iter(map(int, fields[9+3*nv:n]))
    edges = [(order.index(next(data)), order.index(next(data))) for _ in range(ne)]
    zones = dict(zip(edges, values[n:n+ne]))
    uses = {}
    offset = n+ne
    directed = []
    for face in range(nf):
        sequence = []
        for _ in range(next(data)):
            token = next(data)
            edge = edges[abs(token)-1]
            name = (face, edge, token > 0)
            if name in uses:
                raise ValueError(('duplicate use', key, name))
            sequence.append(name)
            samples = values[offset:offset+40]
            offset += 40
            for i in range(0, 40, 8):
                if dist(samples[i+2:i+5], samples[i+5:i+8]) > zones[edge]:
                    raise ValueError(('zone exceeded', key, name))
            uses[name] = samples
        directed.append(sequence)
    return dict(key=key, counts=(nv, ne, nf), graph=graph, points=points, zones=zones,
                raw=fields[9+3*nv:n], directed=directed, uses=uses, mass=values[4:9],
                triangles=int(fields[-1]) if local else 0, bound=values[-2] if local else 0.)


def report(original, local):
    stats = Counter()
    maxima = {}
    limits = dict(vertex=1.e-9, zone=1.e-10, uv=1.e-9, edge=1.e-9, lift=1.e-9, properties=1.e-7)
    for i, (ref, candidate) in enumerate(zip(original.splitlines(), local.splitlines(), strict=True), 1):
        a, b = decode(ref, False), decode(candidate, True)
        if a['key'] != i or b['key'] != i:
            raise ValueError(('case order', i))
        for field in ('counts', 'graph', 'directed'):
            if a[field] != b[field]:
                raise ValueError((field, i, a[field], b[field]))
        stats['cases'] += 1
        stats['raw_numbering_equal'] += a['raw'] == b['raw']
        stats['faces'] += a['counts'][2]
        stats['edges'] += len(a['zones'])
        stats['uses'] += len(a['uses'])
        stats['triangles'] += b['triangles']
        stats['zones_bit_equal'] += sum(a['zones'][e] == b['zones'][e] for e in a['zones'])
        stats['mass_bit_equal'] += struct.pack('5d', *a['mass']) == struct.pack('5d', *b['mass'])
        errors = dict(zone=max(abs(v-b['zones'][e]) for e, v in a['zones'].items()),
                      vertex=max(dist(p,q) for p,q in zip(a['points'], b['points'])),
                      properties=operations.error(b['mass'], a['mass']), bound=b['bound'])
        for name, start, end in [('uv', 0, 2), ('edge', 2, 5), ('lift', 5, 8)]:
            errors[name] = max(dist(p[j+start:j+end], b['uses'][k][j+start:j+end])
                               for k,p in a['uses'].items() for j in range(0, 40, 8))
        if b['triangles'] <= 0 or not 0. < b['bound'] <= max(b['zones'].values()):
            raise ValueError(('invalid certified shell', i))
        for key, value in errors.items():
            if key in limits and value > limits[key]:
                raise ValueError(('reference mismatch', i, key, value))
            if key not in maxima or maxima[key]['value'] < value:
                maxima[key] = dict(value=value, case=i)
    return dict(totals=dict(stats), maxima=maxima)


def fixtures(count):
    """Reindex the two independent series without changing their stock dimensions."""
    mixed = [row for name, row, *_ in operations.cases(1000) if name == 'rim']
    extra = [row for _, row, _ in blends.cases(count, 'rim')]
    native, local = [], []
    for i, row in enumerate(mixed + extra, 1):
        fields = row.split()
        if fields[0] != '6' or len(fields) != 7+4*int(fields[6]):
            raise ValueError(('invalid fixture', i))
        cuts = ['0', '0']
        for j in range(7, len(fields), 4):
            end = float(fields[j+2]) > 0.
            if cuts[end] != '0' or fields[j+3] != fields[4]:
                raise ValueError(('unexpected selection', i))
            cuts[end] = fields[j+3]
        native.append(f'{i} {row}\n')
        local.append(f'{i} {fields[1]} {fields[3]} {cuts[0]} {cuts[1]}\n')
    return ''.join(native), ''.join(local)


def compare(args):
    native, local = fixtures(args.count)
    mode = '--rim-shell'
    ref = rails.run(args.original, native, mode)[0]
    out = rails.run(args.local, local, mode)[0]
    data = report(ref, out)
    if data['totals']['cases'] != len(local.splitlines()):
        raise ValueError('missing shell')
    for binary in args.replay:
        if rails.run(binary, local, mode)[0] != out:
            raise ValueError(('replay mismatch', binary))
    checked = 0
    if args.checked:
        checked = 100
        sample = ''.join(local.splitlines(True)[:checked])
        if rails.run(args.checked, sample, mode)[0] != ''.join(out.splitlines(True)[:checked]):
            raise ValueError('sanitizer mismatch')
    data.update(seed=blends.SEED, replays=len(args.replay), checked=checked)
    for name, content in (('input', native), ('local', out), ('smlib', ref)):
        data[name+'_sha256'] = sha256(content.encode()).hexdigest()
    return data


def timing(args):
    """Time the committed geometry and material measurements, then compare all outputs."""
    native, local = fixtures(0)
    inputs = {'local': (args.local, local), 'smlib': (args.original, native)}
    times = {name: [] for name in inputs}
    expected = {}
    for epoch in range(6):
        for name in (('local', 'smlib') if epoch % 2 else ('smlib', 'local')):
            binary, payload = inputs[name]
            out, elapsed = rails.run(binary, payload, '--time-rim-shell')
            samples = list(map(int, elapsed.splitlines()))
            if len(samples) != 100 or min(samples) <= 0 or len(out.splitlines()) != 100:
                raise ValueError(('invalid timing sample', epoch, name))
            if not epoch:
                expected[name] = out
            elif out != expected[name]:
                raise ValueError(('changed timed result', epoch, name))
            else:
                times[name].append(sum(samples))
    result = report(expected['smlib'], expected['local'])
    ns = {name: median(values)/100 for name, values in times.items()}
    result.update(total_ns=times, median_ns_per_body=ns, ratio=ns['smlib']/ns['local'],
                  warmups=1, input_sha256=sha256(native.encode()).hexdigest())
    for name, out in expected.items():
        result[name+'_sha256'] = sha256(out.encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'original', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--checked', type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--time', action='store_true', help='time the 100 original mixed cases only')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive extra case count required')
    result = timing(args) if args.time else compare(args)
    args.output.write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    print(result)
