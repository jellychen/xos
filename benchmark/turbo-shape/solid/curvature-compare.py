#!/usr/bin/env python3
"""Compare actual native blend controls, corner sets, topology and volume."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from math import comb, dist, isfinite
from struct import pack
from subprocess import run


def cases():
    """Emit all directed box wedges and independent two-edge requests."""
    for size in ((20, 10, 5), (32, 18, 13), (17.25, 16.75, 8.5), (60, 90, 50)):
        for axis in range(3):
            positions = [(s / 2,) if i == axis else (0, s) for i, s in enumerate(size)]
            for pick in product(*positions):
                for radius in (.25, 1, 2):
                    yield ("G", *size, radius, 1, 0, *pick)
                for a, b in ((1, 2), (.25, 1.5), (2, 2)):
                    for flip in (0, 1):
                        yield ("T", *size, a, b, flip, *pick)

    for flip in (0, 1):
        yield ("T", 20, 10, 5, 1, 2, flip, 10, 0, 5, 10, 10, 0)
    for a, b in ((0, 1), (1, 0), (-1, 1), (1, -1), (21, 1), (1, 21)):
        yield ("T", 20, 10, 5, a, b, 0, 10, 0, 5)
    yield ("T", 20, 10, 5, 1, 2, 0, 10, 0, 5, 10, 0, 5)
    for a, b in ((2, 5), (10, 1), (10, 5)):
        yield ("T", 20, 10, 5, a, b, 0, 10, 0, 5)
    yield ("G", 20, 5, 5, 5, 1, 0, 10, 0, 5)
    for radius in (5, 8, 21):
        yield ("G", 20, 10, 5, radius, 1, 0, 10, 0, 5)


def replay(program, requests, local=False, nvidia=False):
    """Launch a real kernel process and enforce exactly one reply per request."""
    lines = []
    for case in requests:
        if nvidia:
            case = (*case[1:4], *case[7:10], case[4], case[5])
        lines.append(" ".join(map(str, case)))
    args = [program, "--compare"] if local else [program]
    out = run(args, input="\n".join(lines) + "\n", text=True, capture_output=True, check=True)
    replies = out.stdout.splitlines()
    if len(replies) != len(requests):
        raise ValueError(f"truncated stream from {program}")
    return replies


def parallel_replay(program, requests, jobs):
    """Use isolated native sessions and preserve the original request order."""
    chunk = (len(requests) + jobs - 1) // jobs
    groups = [requests[i:i + chunk] for i in range(0, len(requests), chunk)]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        batches = pool.map(lambda part: replay(program, part), groups)
        return [line for batch in batches for line in batch]


def decode(reply, nvidia=False):
    """Read native tensor storage, retaining only the actual trimmed cubic span."""
    status, *values = reply.split()
    if status == "rejected":
        return None
    if status != "ok":
        raise ValueError(f"invalid kernel reply {reply[:120]}")
    topology = tuple(map(int, values[:3]))
    volume = float(values[4 if nvidia else 3])
    cursor = 5 if nvidia else 4
    vertices = []
    for _ in range(topology[0]):
        vertices.append(tuple(map(float, values[cursor:cursor + 3])))
        cursor += 3
    patches = []
    while cursor < len(values):
        du, dv, u, v = map(int, values[cursor:cursor + 4])
        cursor += 8 if nvidia else 4
        data = [tuple(map(float, values[i:i + 4]))
                for i in range(cursor, cursor + 4 * u * v, 4)]
        cursor += 4 * u * v
        if du == dv == 1:
            continue
        if nvidia:
            if (du, dv, v) != (3, 5, 6) or u not in (4, 7, 10):
                raise ValueError(f"unexpected SMLib support {(du, dv, u, v)}")
            # SMLib can add a short span at either or both ends. Select the
            # unique span with endpoints on native vertices, never by C++ fit.
            def on_vertex(i):
                return min(dist(data[i][:3], p) for p in vertices) < 1e-9
            first, = (i for i in range(0, u - 1, 3) if on_vertex(i) and on_vertex(i + 3))
            data = [data[j * u + first + i] for i in range(4) for j in range(v)]
            u = 4
        patches.append(((du, dv, u, v), data))
    if cursor != len(values):
        raise ValueError("truncated control net")
    return topology, volume, vertices, patches


def gap(left, right):
    """Compare all homogeneous components in actual native parameter order."""
    if left[0] != right[0]:
        return float("inf")
    return max(dist(a, b) for a, b in zip(left[1], right[1], strict=True))


def unordered(left, right, measure):
    """Find a bijection between rings or surfaces, with unmodified control order."""
    if len(left) != len(right):
        return float("inf")
    pending = list(right)
    error = 0.
    for first in left:
        best = min(range(len(pending)), key=lambda i: measure(first, pending[i]))
        residual = measure(first, pending.pop(best))
        if not isfinite(residual):
            return float("inf")
        error = max(error, residual)
    return error


def surface_bound(first, second):
    """Bound the error over the complete unit-weight tensor, not a sample grid."""
    if first[0] != second[0]:
        return float("inf")
    du, dv, u, v = first[0]
    if (du, dv, u, v) != (3, 5, 4, 6):
        raise ValueError("unexpected clipped quintic shape")

    def maximum(degree, i):
        t = i / degree
        return comb(degree, i) * t**i * (1 - t)**(degree - i)

    bound = 0.
    for index, (left, right) in enumerate(zip(first[1], second[1], strict=True)):
        if not left[3] == right[3] == 1.:
            raise ValueError("rational quintic encountered")
        i, j = divmod(index, v)
        bound += dist(left, right) * maximum(du, i) * maximum(dv, j)
    return bound


def signature(record):
    """Compare IEEE-754 bits including signed zero, independent of item numbering."""
    topology, volume, vertices, patches = record
    points = sorted(pack("!3d", *p) for p in vertices)
    nets = sorted((shape, b"".join(pack("!4d", *p) for p in data))
                  for shape, data in patches)
    return topology, pack("!d", volume), points, nets


def compare(case, local, native, errors, counts):
    """Enforce the same outcome and check every successful result."""
    label = case[0]
    result = decode(local)
    ref = decode(native, label == "G")
    if result is None or ref is None:
        if result != ref:
            raise ValueError(f"status mismatch {case}: {local[:40]} vs {native[:85]}")
        counts[label + "_refused"] += 1
        return
    if result[0] != ref[0] or len(result[3]) != (len(case) - 7) // 3:
        raise ValueError(f"topology mismatch {case}")
    values = {
        "corner": unordered(result[2], ref[2], dist),
        "control": unordered(result[3], ref[3], gap),
        "relative_volume": abs(result[1] - ref[1]) / ref[1],
    }
    if label == "G":
        values["surface_bound"] = unordered(result[3], ref[3], surface_bound)
    for key, value in values.items():
        errors[label + "_" + key] = max(value, errors[label + "_" + key])
        if value > 1e-9:
            counts[label + "_" + key + "_over_1e-9"] += 1
        if value > 1e-7:
            counts[label + "_" + key + "_over_1e-7"] += 1
        # Report tighter misses separately. The 1e-6 ceiling only guards
        # against future regressions in the native comparison.
        limits = {"control": 1e-6, "relative_volume": 1e-6, "surface_bound": 1e-6}
        bound = limits.get(key, 1e-9) if label == "G" else 1e-9
        if not isfinite(value) or value > bound:
            raise ValueError(f"{key} residual {value} for {case}")
    counts[label + "_bitwise"] += int(signature(result) == signature(ref))
    counts[label + "_closed"] += 1
    counts[label + "_controls"] += sum(len(p[1]) for p in result[3])


def main():
    """Run the strict common-domain suite and print separate scope probes."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local")
    parser.add_argument("smlib")
    parser.add_argument("solidcore")
    parser.add_argument("--jobs", type=int, choices=range(1, 9), default=4)
    args = parser.parse_args()
    errors = Counter()
    counts = Counter()
    for kind, program in (("G", args.smlib), ("T", args.solidcore)):
        inputs = [c for c in cases() if c[0] == kind]
        local = replay(args.local, inputs, local=True)
        native = (replay(program, inputs, nvidia=True) if kind == "G"
                  else parallel_replay(program, inputs, args.jobs))
        for c, a, b in zip(inputs, local, native, strict=True):
            compare(c, a, b, errors, counts)
    print(" ".join(f"{k}={v}" for k, v in sorted(counts.items())))
    print(" ".join(f"{k}={v:.9g}" for k, v in sorted(errors.items())))
    probes = [("G", 20, 10, 5, r, 1, 0, 10, 0, 5) for r in (1, 5)]
    for ident, exe in (("local", args.local), ("SMLib", args.smlib), ("SolidCore", args.solidcore)):
        replies = replay(exe, probes, local=ident == "local", nvidia=ident == "SMLib")
        for probe, response in zip(probes, replies, strict=True):
            print(ident, "radius", probe[4], *response.split()[:6 if ident == "SMLib" else 5])


if __name__ == "__main__":
    main()
