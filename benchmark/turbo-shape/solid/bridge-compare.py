"""Verify held bridges against the original SolidCraft station solver."""

import itertools
import math
import pathlib
import subprocess
import sys


def requests():
    """Cross all 16 order pairs with station, seam, direction and crown changes."""
    for a, b in itertools.product(range(4), repeat=2):
        for sample, offset, shift, mode, ca, cb in [
            (5, 0, 0, 0, 0, 0),
            (6, 1, 0, 0, -0.9, 0.7),
            (9, -2, 0, 1, 0.25, -0.1),
            (17, 0.25, 0, 2, -0.4, 0.75),
            (33, -0.25, 0.5, 3, 0.3, 0),
            (51, -0.5, -0.25, 0, -0.25, 0.25),
        ]:
            align = [int(bool(mode & 2)), 13, 4.25, 3, 16, 4.1 + shift, 3 + offset]
            seam = [mode & 1, 10, 8, 3, 20, 8 + shift, 3 + offset]
            yield [0, 0, 0, 10, 8, 3, 20, shift, offset, 10, 8, 3,
                   a, b, ca, cb, sample, *align, *seam,
                   2, 10, 4, 3, 10, 3, 3, 1, 20, 4 + shift, 3 + offset]
        for count in [9, 12, 23]:
            yield [0, 0, 0, 10, 8, 3, 20, 0, 0, 10, 8, 3,
                   a, b, -0.1, 0.2, count, *([0] * 7), 1, 10, 0, 3, 20, 0, 3,
                   2, 10, 4, 3, 10, 8, 1.5, 2, 20, 8, 1.5, 20, 4, 3]
    base = [0, 0, 0, 10, 8, 3, 20, 0, 1, 10, 8, 3, 3, 3, 0, 0, 401,
            *([0] * 14), 1, 10, 4, 3, 1, 20, 4, 4]
    yield base
    for index, value in [(12, 4), (13, 4), (14, 3.1), (15, -0.901),
                         (16, 4), (16, 402), (32, 999), (36, 999)]:
        bad = base.copy()
        bad[index] = value
        yield bad
    yield base[:31] + [0] + base[35:]
    yield base[:31] + [2, 10, 4, 3, 0, 4, 3] + base[35:]


def run(program, data):
    return subprocess.run([program], input=data, check=True, stdout=subprocess.PIPE).stdout.splitlines()


def compare(rows, reference, actual):
    """No orientation flip or parameter reordering is allowed for these fixtures."""
    if len(rows) != len(reference) or len(rows) != len(actual):
        raise ValueError("Incomplete bridge reply")
    gap = residual = 0.0
    poles = failed = 0
    for i, (row, left, right) in enumerate(zip(rows, reference, actual)):
        if left == b"refused" or right == b"refused":
            if left != right:
                raise ValueError((i, row, left[:30], right[:30]))
            failed += 1
            continue
        p, q = list(map(float, left.split())), list(map(float, right.split()))
        cut = 3 + row[16] + 4 + 2 * (row[12] + row[13] + 2)
        count = row[16] * (row[12] + row[13] + 2)
        if (len(p) != len(q) or len(p) != cut + count * 3
                or p[:2] != q[:2] or p[3:cut] != q[3:cut]
                or not all(map(math.isfinite, p + q))):
            raise ValueError((i, "layout or knots"))
        distance = max(abs(x-y) for x, y in zip(p[cut:], q[cut:]))
        residual = max(residual, distance)
        poles += count
        gap = max(gap, abs(p[2] - q[2]))
        if distance > 1e-8 or gap > 1e-10:
            raise ValueError((i, row, distance, gap))
    if failed != 10:
        raise ValueError(f"Unexpected refusal count {failed}")
    print(f"requests={len(rows)} refused={failed} poles={poles} "
          f"max_coordinate={residual:.9g} max_gap={gap:.9g}")


if __name__ == "__main__":
    fixtures = list(requests())
    data = "".join(" ".join(map(str, row)) + "\n" for row in fixtures).encode()
    source = pathlib.Path(sys.argv[1])
    if source.suffix == ".txt":
        expected = source.read_bytes().splitlines()
    else:
        expected = run(source, data)
        if len(sys.argv) > 3:
            pathlib.Path(sys.argv[3]).write_bytes(b"\n".join(expected) + b"\n")
    compare(fixtures, expected, run(sys.argv[2], data))
