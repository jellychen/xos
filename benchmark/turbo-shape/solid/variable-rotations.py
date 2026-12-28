"""Compare arbitrary world-space circular arc families against the independent SMLib driver."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
from random import Random
import struct
import subprocess


def vector(rng):
    """Sample an isotropic unit vector."""
    v = [rng.gauss(0., 1.) for _ in range(3)]
    norm = math.hypot(*v)
    return [x / norm for x in v]


def generate(count):
    """Rotate and translate each contact independently, with explicit threshold probes."""
    rng = Random(0x1CA05)
    for i in range(count):
        data = [i, 8]
        for j in range(8):
            x = vector(rng)
            v = vector(rng)
            dot = sum(a*b for a, b in zip(x, v))
            y = [b-dot*a for a,b in zip(x,v)]
            norm = math.hypot(*y)
            angle = rng.uniform(2., 178.)
            if i % 5 == 0:
                threshold = (45., 90., 135.)[i // 5 % 3]
                angle = threshold + (0., 1.e-11, -1.e-11, 9.e-11, -9.e-11,
                                     1.1e-10, -1.1e-10, 1.e-7)[j]
            c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
            radius = 10.**rng.uniform(-2., 2.)
            data.extend(rng.uniform(-50., 50.) for _ in range(3))
            data.extend(radius*a for a in x)
            data.extend(radius*(c*a+s*b/norm) for a,b in zip(x,y))
        yield " ".join(map(str, data)) + "\n"


def sample(driver, data):
    return subprocess.check_output([driver, "--contacts"], input=data, text=True, timeout=90).splitlines()


def value(bits):
    return struct.unpack(">d", struct.pack(">Q", int(bits)))[0]


def compare(args):
    if args.groups <= 0:
        raise ValueError("expected a positive group count")
    cases = list(generate(args.groups))
    sizes = Counter()
    mismatch = Counter()
    max_error = 0.
    worst = None
    for start in range(0, len(cases), 128):
        data = "".join(cases[start:start+128])
        left, right = (sample(driver, data) for driver in (args.local, args.native))
        for i, (a,b,request) in enumerate(zip(left,right,cases[start:start+128],strict=True),start):
            x, y = iter(a.split()), iter(b.split())
            if next(x) != str(i) or next(y) != str(i):
                raise ValueError(("missing group",i))
            for j in range(8):
                for tag in ("initial","common"):
                    width = int(next(y))
                    if width not in range(4,8) or int(next(x)) != width:
                        raise ValueError(("control count", i, j, tag, request))
                    sizes[tag + str(width)] += 1
                    for k in range(width*3):
                        u, v = next(x), next(y)
                        if u != v:
                            error = abs(value(u)-value(v))
                            if not math.isfinite(error):
                                raise ValueError(("nonfinite",i,j,k))
                            mismatch[tag] += 1
                            if error > max_error:
                                worst, max_error = [i, j, tag, k], error
            if next(x,None) is not None or next(y,None) is not None:
                raise ValueError(("unexpected output",i))
    report = dict(groups=len(cases), counts=sizes, different=mismatch, max_error=max_error, worst=worst)
    print(report)
    args.output.write_text(json.dumps(report,indent=2,sort_keys=True)+"\n")
    if mismatch:
        raise SystemExit("world contact differences")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local","native","output"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--groups",type=int,default=12500)
    compare(parser.parse_args())
