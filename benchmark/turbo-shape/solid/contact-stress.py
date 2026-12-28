"""Check complete circular contact queries against exact binary64 open-solid volumes."""

import argparse
from collections import Counter
import hashlib
import math
from pathlib import Path
import random
import runpy


ROUND = runpy.run_path(str(Path(__file__).with_name("contact-round.py")))
DRIVER = ROUND["CONTACT"]
PIN = ROUND["pin"]
SLEEVE = ROUND["sleeve"]
BOX = DRIVER["box"]
FEV = ROUND["FEV"]


def perturb(value, level, scale):
    """Probe exact contact and both sides of one ULP, 2^-32, 2^-18 and bulk motion."""
    if not level:
        return value
    if abs(level) == 1:
        return math.nextafter(value, math.copysign(math.inf, level))
    return value + math.copysign(scale * (2**-32, 2**-18, .125)[abs(level)-2], level)


def geometry(index, rng):
    """Vary dimensions independently and give each fixture a distinct axial station."""
    scale = 2. ** rng.randrange(-3, 6)
    x, y = (rng.randrange(-16384, 16385) * scale / 8 for _ in range(2))
    z = (index - 50000) / 32
    unit = rng.randrange(4, 65) * scale / 8
    bore = 5 * unit
    radius = bore + rng.randrange(2, 25) * scale / 2
    height = rng.randrange(1, 33) * scale
    family = index % 10
    level = (index // 10) % 9 - 4
    tube = SLEEVE(radius, bore, x, y, z, height)

    def move(value):
        return perturb(value, level, scale)

    if family == 0:
        return tube, PIN(move(bore), x, y, z, height)
    if family == 1:
        return tube, PIN(4*unit, x, move(y-unit), z, height)
    if family == 2:
        return tube, PIN(radius, x, y, move(z+height), height)
    if family == 3:
        return tube, SLEEVE(2*unit, unit, move(x+radius+2*unit), y, z, height)
    if family == 4:
        return tube, SLEEVE(move(bore), 2*unit, x, y, z-height/2, height)
    if family == 5:
        return PIN(3*unit, x, y, z, height), PIN(2*unit, move(x-3*unit), y+4*unit, z, height)
    if family == 6:
        return tube, BOX(move(x+radius), y-unit, z, (unit, 2*unit, height))
    if family == 7:
        return tube, BOX(x-3*unit, y-4*unit, z, (6*unit, 8*unit+level*scale/32, height))
    if family == 8:
        return PIN(bore, x, y, z, height), BOX(move(x+3*unit), y+4*unit, z, (unit, unit, height))
    return tube, BOX(x, y, move(z+height), (radius, radius, height))


def run(binary, count, seed):
    rng = random.Random(seed)
    inputs, outputs = hashlib.sha256(), hashlib.sha256()
    tally = Counter()
    for start in range(0, count, 1024):
        pairs, lines = [], []
        for i in range(start, min(start+1024, count)):
            a, b = geometry(i, rng)
            pairs.append((a, b, ROUND["expected"](a, b)))
            lines.extend(DRIVER["row"]("I", *pair) for pair in ((a, b), (b, a)))
        results = DRIVER["replay"](binary, lines)
        for digest, rows in ((inputs, lines), (outputs, results)):
            digest.update(("\n".join(rows)+"\n").encode())
        for i, (a, b, truth) in enumerate(pairs):
            forward, reverse = map(ROUND["read"], results[2*i:2*i+2])
            status, left, right = forward
            if (status not in (truth, "undecided") or left != FEV[a[0]] or right != FEV[b[0]]
                    or reverse != (status, right, left)):
                raise AssertionError((start+i, a, b, truth, forward, reverse))
            tally[(truth, status)] += 1
    if not tally["yes", "yes"] or not sum(n for (t, _), n in tally.items() if t == "no"):
        raise AssertionError("missing clearances or material overlaps")
    if count == 100000 and seed == 27031 and tally["yes", "yes"] < 52621:
        raise AssertionError(("lost clearance proofs", tally))
    print("pairs", count, "queries", 2*count, "exact/local", dict(tally))
    print("inputs", inputs.hexdigest(), "outputs", outputs.hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--local", required=True, type=Path)
    parser.add_argument("--count", default=100000, type=int)
    parser.add_argument("--seed", default=27031, type=int)
    args = parser.parse_args()
    run(args.local.resolve(), args.count, args.seed)
