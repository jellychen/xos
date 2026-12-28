"""Match fillet surfaces to later face trims by the entire original binary tensor."""
import argparse
from pathlib import Path
import struct


def read(stream, count):
    data = stream.read(count)
    if len(data) != count:
        raise ValueError('Truncated native observation')
    return data


def number(stream):
    return struct.unpack('I', read(stream, 4))[0]


def tensor(stream):
    """Read degree, both knot arrays and all Cartesian poles without rounding."""
    if number(stream) != 3:
        raise ValueError('Missing net')
    net = bytearray(struct.pack('I', 3))
    size = 1
    invalid = False
    for _ in range(2):
        header = read(stream, 8)
        n, d = struct.unpack('II', header)
        size *= n
        knots = read(stream, 8*(n+d+1))
        values = struct.unpack(f'{n+d+1}d', knots)
        invalid |= any(x > y for x, y in zip(values, values[1:]))
        net.extend(header)
        net.extend(knots)
    net.extend(read(stream, 24*size))
    return bytes(net), invalid


def observations(stream, profiles):
    """Bound memory to one model. Preserve empty model records and path order."""
    rows = []
    index = 0
    while data := stream.read(4):
        tag, = struct.unpack('I', data)
        if tag == 0:
            if index:
                yield rows
            if number(stream) != index % 1024:
                raise ValueError('Unexpected model order')
            index += 1
            rows = []
        elif profiles and tag == 1:
            source = bytearray(data + read(stream, 8))
            for _ in range(3):
                header = read(stream, 8)
                n, d = struct.unpack('II', header)
                source.extend(header)
                source.extend(read(stream, 8*(4*n+d+1)))
            net, _ = tensor(stream)
            rows.append((net, source))
        elif not profiles and tag == 4:
            net, invalid = tensor(stream)
            xy = bytearray()
            for _ in range(number(stream)):
                for _ in range(number(stream)):
                    xy.extend(read(stream, 16*number(stream)))
            domains = read(stream, 64)
            after, bad = tensor(stream)
            if bad and not invalid:
                raise ValueError('New invalid tensor after trimming')
            rows.append((net, invalid, xy, domains, after))
        else:
            raise ValueError('Unexpected observation')
    if index != 2048:
        raise ValueError('Incomplete sample set')
    yield rows


def pair(source, trims, output):
    """Require a unique input for each face. Do not rely on source and face traversal order."""
    unused = 0
    for i, (nets, faces) in enumerate(zip(observations(source, True),
                                           observations(trims, False), strict=True)):
        output.write(struct.pack('II', 0, i % 1024))
        candidates = dict(nets)
        if len(candidates) != len(nets):
            raise ValueError('Ambiguous tensor')
        for net, invalid, xy, domains, after in faces:
            output.write(candidates.pop(net))
            output.write(struct.pack('I', invalid))
            if invalid:
                continue
            output.write(struct.pack('I', len(xy)//16))
            output.write(xy)
            output.write(domains)
            output.write(after)
        unused += len(candidates)
    print('Untrimmed paths without a matching face', unused)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('profiles', 'trims', 'paired'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    with args.profiles.open('rb') as a, args.trims.open('rb') as b, args.paired.open('wb') as c:
        pair(a, b, c)
