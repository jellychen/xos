"""Compare finite axis stations, analytic coincidence and ordered meeting levels."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def fixture(i, rng):
    def vector():
        return [rng.uniform(-4., 4.) for _ in range(3)]

    def unit(v):
        length = math.hypot(*v)
        return [x / length for x in v]

    def moved(p, d, amount):
        return [a + amount * b for a, b in zip(p, d)]

    p, z, start, direction = vector(), unit(vector()), vector(), vector()
    a = b = i % 5
    reach = 10. ** rng.randint(-1, 4)
    tol = 10. ** rng.randint(-9, -2)
    r, t, h = rng.uniform(2., 5.), rng.uniform(.25, 1.), rng.uniform(.05, 1.25)
    s, u, v = r, t, h
    q, k = p, z
    mode = (i // 5) % 12
    if mode == 1:
        q = moved(p, unit(vector()), tol * rng.uniform(.8, 1.2))
    elif mode == 2:
        k = unit(moved(z, unit(vector()), tol / reach * rng.uniform(.5, 2.)))
    elif mode == 3:
        k = [-x for x in z]
    elif mode == 4:
        s += rng.uniform(-2., 2.) * tol
        v += rng.uniform(-2., 2.) * tol / reach
    elif mode == 5:
        q = moved(p, z, 1.e4)
    elif mode == 6:
        b = (a + 1) % 5
    elif mode == 7:
        q, k = vector(), unit(vector())
    elif mode == 8:
        z = k = [0., 0., 1.]
        p = q = [0., 0., 0.]
        direction = [1., 0., 0.]
        r = s = 3.
        t = u = 1.
        start = [0., 0., (i // 60) % 3]
    elif mode == 9:
        q = moved(p, unit(vector()), tol * 10.)
        start, direction = p, z
    elif mode == 10:
        k = unit(moved(z, unit(vector()), 4. * tol / reach))
    elif mode == 11:
        tol = 0.
        if a == 4:
            r, b, s = 0., 3, t
    return [a, b, *p, *z, *q, *k, *start, *direction, r, t, h, s, u, v, tol, reach]


def run(path, data, count):
    output = subprocess.run([path], input=data, stdout=subprocess.PIPE, check=True).stdout
    if len(output.splitlines()) != count:
        raise ValueError(f"incomplete output from {path}")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native", "rust", "smlib", "body", "out"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    parser.add_argument("--body-replay", type=Path, action="append", default=[])
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--seed", type=int, default=74373)
    args = parser.parse_args()
    if args.count < 1:
        parser.error("count must be positive")
    bodies = subprocess.check_output([args.body, "--emit"])
    for binary in args.body_replay:
        if subprocess.check_output([binary, "--emit"]) != bodies:
            raise ValueError(f"non-reproducible bodies from {binary}")
    checked = subprocess.check_output([args.rust, "--body"], input=bodies)
    if checked != b"ok\n" * 512:
        raise ValueError("incomplete body checks")
    rng = random.Random(args.seed)
    data = "".join(" ".join(map(str, fixture(i, rng))) + "\n" for i in range(args.count)).encode()
    local = run(args.native, data, args.count)
    for binary in args.replay:
        if run(binary, data, args.count) != local:
            raise ValueError(f"non-reproducible results from {binary}")
    native = run(args.smlib, data, args.count)
    rust = run(args.rust, data, args.count)
    failures = {}
    different = [0] * 5
    counts = [0, 0, 0]
    equal = [0, 0, 0]
    error = [0., 0., 0.]
    positive = [0, 0]
    for i, (ours, ref, original) in enumerate(zip(local.splitlines(), native.splitlines(), rust.splitlines())):
        line = list(map(float, ours.split()))
        expected = list(map(float, original.split()))
        positive[0] += int(ref)
        positive[1] += int(expected[0])
        if line.pop(0) != int(ref):
            failures.setdefault("coaxial", []).append(i)
        if line.pop(0) != expected.pop(0):
            failures.setdefault("same_surface", []).append(i)
        for j in range(3):
            n, m = int(line.pop(0)), int(expected.pop(0))
            if n != m:
                failures.setdefault("count" + str(j), []).append(i)
            x, y = line[:n], expected[:m]
            line, expected = line[n:], expected[m:]
            for a, b in zip(x, y):
                counts[j] += 1
                if struct.pack("d", a) == struct.pack("d", b):
                    equal[j] += 1
                else:
                    different[i % 5] += 1
                diff = abs(a - b) / max(1., abs(a), abs(b))
                error[j] = max(error[j], diff)
                if not diff <= 1.e-10:
                    failures.setdefault("value" + str(j), []).append(i)
        if line or expected:
            raise ValueError(f"extra fields at {i}")
    if failures:
        raise ValueError({k: (len(v), v[:8]) for k, v in failures.items()})
    report = dict(seed=args.seed, count=args.count, replays=len(args.replay),
                  coaxial_true=positive[0], same_true=positive[1], values=counts,
                  bodies=len(checked.splitlines()), body_replays=len(args.body_replay),
                  bodies_sha256=hashlib.sha256(bodies).hexdigest(),
                  different_by_kind=different, bit_equal=equal, max_scaled_error=error,
                  input_sha256=hashlib.sha256(data).hexdigest(),
                  result_sha256=hashlib.sha256(local).hexdigest())
    result = json.dumps(report, sort_keys=True, indent=2)
    print(result)
    args.out.write_text(result + "\n")


if __name__ == "__main__":
    main()
