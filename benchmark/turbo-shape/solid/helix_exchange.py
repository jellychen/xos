"""Exchange screw-swept STEP files and distinguish unsupported sources from wrong geometry."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import tempfile

from helices import cases, errors, topology


def execute(*command, data=None):
    result = subprocess.run(command, input=data, capture_output=True, timeout=300)
    if result.returncode:
        raise RuntimeError(result.stderr[-900:])
    return result.stdout


def documents(stream, count):
    start = 0
    for _ in range(count):
        size = int.from_bytes(stream[start:start+4], 'little')
        start += 4
        if size <= 0 or start+size > len(stream):
            raise RuntimeError('invalid STEP frame')
        yield stream[start:start+size]
        start += size
    if start != len(stream):
        raise RuntimeError('extra STEP frames')


def corruptions(content):
    """Change a cylinder independently of its bounded rails."""
    support = re.search(rb"#(\d+)=CYLINDRICAL_SURFACE\('',#\d+,([^)]+)\)", content)
    if not support:
        raise RuntimeError('missing cylinder fixture')
    yield content[:support.start(2)] + b'1111.0' + content[support.end(2):]
    face = re.search(rb"ADVANCED_FACE\('',\(#[0-9]+\),#" + support[1] + rb",\.([TF])\.", content)
    if not face:
        raise RuntimeError('missing cylinder sense')
    sense = b'F' if face[1] == b'T' else b'T'
    yield content[:face.start(1)] + sense + content[face.end(1):]


def check_reexport(args, root, native, incidence):
    """Reconstruct the rewritten Rust documents in Rust and verify the resulting solids."""
    output = root/'rewritten.bin'
    with output.open('wb') as stream:
        for i in range(args.count):
            data = (root/f'roundtrip-{i}.step').read_bytes()
            stream.write(len(data).to_bytes(4, 'little'))
            stream.write(data)
    imported = execute(args.reference, '--read-step', output, root/'gaps.txt').splitlines()
    gaps = (root/'gaps.txt').read_text().splitlines()
    if len(imported) != args.count or len(gaps) != args.count:
        raise RuntimeError('missing reexport measurements')
    peak = [0., 0., 0.]
    largest = 0.
    for i, line in enumerate(imported):
        fields = line.split()
        if (len(fields) != 9 or int(fields[0]) != i or
                tuple(map(int, fields[1:4])) != incidence[i]):
            raise RuntimeError(('reexport incidence', i, fields))
        diff = errors(list(map(float, fields[4:])), list(map(float, native[i].split()[4:])))
        key, gap = gaps[i].split()
        if not (int(key) == i and 0 <= float(gap) < 1e-8 and all(x < 1e-8 for x in diff)):
            raise RuntimeError(('reexport geometry', i, gap, diff))
        peak = list(map(max, peak, diff))
        largest = max(largest, float(gap))
    return dict(read=len(imported), maximum_error=peak, largest_gap=largest)


def run(args, root):
    source = list(cases(args.count, None))
    rows = ''.join(f'{i} {row[1]}\n' for i, row in enumerate(source)).encode()
    # The C++ exporter verifies its own readback, topology, mesh and mass before emission.
    native = execute(args.local, '--helix-trial', data=rows).splitlines()
    outgoing = root/'local.bin'
    outgoing.write_bytes(execute(args.local, '--helix-step', data=rows))
    imported = execute(args.reference, '--read-step', outgoing).splitlines()
    if len(native) != args.count or len(imported) != args.count:
        raise RuntimeError('missing STEP measurements')
    peak = [0., 0., 0.]
    for i, (a, b) in enumerate(zip(native, imported)):
        a, b = a.split(), b.split()
        if int(a[0]) != i or len(a) != 9 or len(b) != 9 or a[:4] != b[:4]:
            raise RuntimeError(('incidence', a, b))
        diff = errors(list(map(float, a[4:])), list(map(float, b[4:])))
        if not all(x < 1e-8 for x in diff):
            raise RuntimeError(('measurements', a, b))
        peak = list(map(max, peak, diff))

    incoming = execute(args.reference, '--helix-step', data=rows)
    local, reference = Counter(), Counter()
    records = []
    incidences = []
    rejected = 0
    incoming_peak = [0., 0.]
    for i, content in enumerate(documents(incoming, args.count)):
        path = root/'upstream.step'
        path.write_bytes(content)
        copy = root/f'roundtrip-{i}.step'
        result = execute(args.local, '--inspect-step', path, copy).decode().splitlines()
        status = result[0]
        own = execute(args.reference, '--inspect-step', path).decode().strip()
        local[status] += 1
        reference[own] += 1
        name, fields, expected, tolerance, counts = source[i]
        records.append([i, name, status, own])
        if status != 'ok 1 0' or len(result) != 2:
            raise RuntimeError(('incoming STEP', i, status))
        body = result[1].split()
        # A joined flank gains a transverse edge at every existing cylindrical seam.
        incidence = counts['cpp']
        if name == 'joined':
            incidence = topology('square', float(fields.split()[1]), [], False)
        incidences.append(incidence)
        if tuple(map(int, body[1:4])) != incidence:
            raise RuntimeError(('incoming topology', i, body, incidence))
        area, volume = map(float, body[4:6])
        diff = [abs(area/expected[0]-1), abs(volume/expected[1]-1)]
        if not (diff[0] < tolerance and diff[1] < 1e-8):
            raise RuntimeError(('incoming mass', i, diff))
        incoming_peak = list(map(max, incoming_peak, diff))
        if name in ('joined', 'square'):
            for broken in corruptions(content):
                path.write_bytes(broken)
                refusal = execute(args.local, '--inspect-step', path).decode().strip()
                if refusal not in ('invalid 0 0', 'unsupported 0 0'):
                    raise RuntimeError(('corrupt cylinder', i, refusal))
                rejected += 1
    reexport = check_reexport(args, root, native, incidences)
    return dict(count=args.count, reexport=reexport, local_self=args.count, local_to_reference=args.count,
                max_outgoing_error=peak, reference_to_local=local, reference_self_parse=reference,
                max_incoming_ideal_error=incoming_peak, corrupt_rejected=rejected, incoming=records)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=32)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        report = run(args, Path(directory))
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(report['reference_to_local'], report['reference_self_parse'])
