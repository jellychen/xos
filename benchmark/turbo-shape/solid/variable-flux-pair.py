"""Join the input profiles to spatial trim edges and later integral calls by exact control nets."""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import runpy
import struct

PAIR = runpy.run_path(str(Path(__file__).with_name('variable-pair.py')))
read, number, tensor = (PAIR[k] for k in ('read', 'number', 'tensor'))


def curve(stream):
    header = read(stream, 8)
    n, d = struct.unpack('II', header)
    return header + read(stream, 8*(4*n+d+1))


def uses(stream, inputs=None, support=None, bounds=None, stats=None, spatial=False):
    count = number(stream)
    vertices = count == 7
    data = bytearray(struct.pack('I', count))
    if vertices:
        count = number(stream)
        data.extend(struct.pack('I', count))
    if count not in (3, 4):
        raise ValueError('Unexpected use count')
    projections = set()
    for _ in range(count):
        reverse, tolerance, interval = read(stream, 4), read(stream, 8), read(stream, 16)
        edge = curve(stream)
        if inputs is not None:
            attempts = inputs.get((support, edge, bounds, interval), set())
            if spatial and not attempts:
                # The spatial edge may have been edited between projection and ShrinkGeometry.
                # Only accept a unique original input, never a closest fit to the UV result.
                keys = [key for key in inputs if key[0] == support and key[2:] == (bounds, interval)]
                if len(keys) != 1 or len(inputs[keys[0]]) != 1:
                    raise ValueError('Ambiguous spatial input')
                edge = keys[0][1]
                attempts = inputs[keys[0]]
                stats['earlier edge'] += 1
            if spatial and (edge, interval) in projections:
                raise ValueError('Reused projection')
            projections.add((edge, interval))
            stats[len(attempts)] += 1
            if len(attempts) == 1:
                actual, = attempts
                stats['changed'] += actual != tolerance
                tolerance = actual
        data.extend(reverse + tolerance + interval + edge)
        if vertices:
            data.extend(read(stream, 48))
    return data


def models(stream, spatial=False):
    faces, measures = [], {}
    index = 0
    stats = Counter()
    inputs = defaultdict(set)
    while data := stream.read(4):
        tag, = struct.unpack('I', data)
        if tag == 0:
            if index:
                yield faces, measures
            if number(stream) != index % 1024:
                raise ValueError('Unexpected model order')
            index += 1
            faces, measures = [], {}
            inputs.clear()
        elif tag == 6:
            support, _ = tensor(stream)
            edge = curve(stream)
            key = (support, edge, read(stream, 32), read(stream, 16))
            inputs[key].add(read(stream, 8))
        elif tag == 4:
            before, bad = tensor(stream)
            if number(stream) != 1:
                raise ValueError('Unexpected number of loops')
            bounds = read(stream, 32)
            initial = bounds + uses(stream, inputs, before, bounds, stats, spatial)
            polygons = bytearray()
            count = number(stream)
            for _ in range(count):
                n = number(stream)
                polygons.extend(struct.pack('I', n))
                polygons.extend(read(stream, 16*n))
            domains = read(stream, 64)
            after, invalid = tensor(stream)
            if invalid and not bad:
                raise ValueError('Invalid after trimming')
            faces.append((before, bad, initial, polygons, domains, after))
        elif tag == 5:
            after, _ = tensor(stream)
            if after in measures:
                raise ValueError('Repeated integration net')
            parameters = uses(stream)+read(stream, 56)
            count = number(stream)
            trims = b''.join(curve(stream) for _ in range(count))
            measures[after] = parameters+struct.pack('I', count)+trims+read(stream, 16)
        else:
            raise ValueError(('Unexpected tag', tag))
    print('Distinct tolerances per initial use', stats)
    if index != 2048:
        raise ValueError('Incomplete sample set')
    yield faces, measures


def pair(source, stream, output, spatial=False):
    """Each record contains independent inputs followed by the corresponding expected data."""
    paths = PAIR['observations'](source, True)
    counts = [0, 0, 0, 0]
    for i, (nets, (faces, measures)) in enumerate(zip(paths, models(stream, spatial), strict=True)):
        output.write(struct.pack('II', 0, i % 1024))
        candidates = dict(nets)
        if len(candidates) != len(nets):
            raise ValueError('Ambiguous source tensor')
        for before, bad, initial, polygons, domains, after in faces:
            output.write(candidates.pop(before))
            measurement = measures.pop(after, None)
            counts[2*bad+bool(measurement)] += 1
            output.write(struct.pack('II', bad, bool(measurement)))
            if not bad:
                output.write(initial)
                output.write(polygons)
                output.write(domains)
                output.write(after)
                if measurement:
                    output.write(measurement)
        if measures:
            raise ValueError(('Unpaired native integral', i, len(measures)))
    print('Valid and descending, without and with integrals',counts)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('profiles', 'trims', 'paired'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--spatial', action='store_true')
    args = parser.parse_args()
    with args.profiles.open('rb') as a, args.trims.open('rb') as b, args.paired.open('wb') as c:
        pair(a, b, c, args.spatial)
