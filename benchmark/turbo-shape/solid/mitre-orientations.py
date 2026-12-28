"""Replay the newly differing mitres at every axis permutation and box corner."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import permutations
import json
import math
from pathlib import Path

import mitres
import radii


def orientations(ids):
    """Keep both selected edges and their radii attached to the original box."""
    for kind, source, _ in radii.cases(12000):
        fields = source.split()
        key = int(fields[0])
        if key not in ids:
            continue
        if kind != "two_distinct" or len(fields) != 16:
            raise ValueError(("unexpected mitre input", source))
        dims = list(map(float, fields[2:5]))
        for index, axes in enumerate(permutations(range(3))):
            for bits in range(8):
                case = fields.copy()
                case[0] = str(100*key + 8*index + bits)
                case[2:5] = [fields[2+j] for j in axes]
                for base in (8, 12):
                    for i, j in enumerate(axes):
                        x = float(fields[base+j])
                        case[base+i] = str(dims[j]-x if bits & (1 << i) else x)
                yield kind, " ".join(case), key


def inverse_map(source, mass, poles):
    """Undo the permutation and reflections in Cartesian coordinates."""
    fields = source.split()
    index, mask = divmod(int(fields[0]) % 100, 8)
    axes = list(permutations(range(3)))[index]
    size = tuple(map(float, fields[2:5]))

    def original(point):
        values = [0.] * 3
        for i, axis in enumerate(axes):
            values[axis] = size[i] - point[i] if mask & (1 << i) else point[i]
        return values

    return mass[:2] + original(mass[2:]), [original(p) + [p[3]] for p in poles]


def sensitivity(rows, records, local):
    """Compare each transformed body with its own kernel's identity result."""
    base = {}
    different = {"curve": [], "mass": [], "maxima": {}, "worst": {}}
    for (_, source, key), line in zip(rows, records, strict=True):
        _, _, mass, knots, poles, _ = mitres.decode(line, local)
        mass, poles = inverse_map(source, mass, poles)
        instance = int(source.split()[0])
        if instance % 100 == 0:
            base[key] = mass, knots, poles
            continue
        properties, parameters, handles = base[key]
        errors = radii.compare(mass, properties)
        for name, value in errors.items():
            if value > different["maxima"].get(name, -1.):
                different["maxima"][name] = value
                different["worst"][name] = dict(case=instance, identity=properties, transformed=mass)
        if max(errors.values()) > mitres.TOLERANCE:
            different["mass"].append(instance)
        if (len(knots) != len(parameters) or
                any(abs(a-b) > mitres.TOLERANCE for a, b in zip(knots, parameters, strict=True)) or
                any(math.dist(a, b) > mitres.TOLERANCE for a, b in zip(poles, handles, strict=True))):
            different["curve"].append(instance)
    return different


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "serial", "tbb", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    previous = json.loads((mitres.RESULTS / "mitre-mass.json").read_bytes())
    current = json.loads((mitres.RESULTS / "mitre-trace.json").read_bytes())
    ids = set(current["different_curve_ids"]) - set(previous["different_curve_ids"])
    rows = list(orientations(ids))
    if Counter(row[2] for row in rows) != {i: 48 for i in ids}:
        raise ValueError("incomplete orientation set")
    commands = {key: [getattr(args, key), "--mitres"] for key in ("smlib", "serial", "tbb")}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        outputs = dict(mitres.replay_batches(pool, commands, rows, args.jobs))
    if outputs["serial"] != outputs["tbb"]:
        raise ValueError("scheduler divergence")
    data = mitres.compare(rows, outputs["smlib"], outputs["serial"])
    data["self_differences"] = {k: sensitivity(rows, outputs[k], k == "serial")
                                for k in ("smlib", "serial")}
    misses = Counter(i // 100 for i in data["different_curve_ids"])
    data["orientation_misses"] = {i: misses[i] for i in sorted(ids)}
    data["samples"] = len(rows)
    data["tolerance"] = mitres.TOLERANCE
    data["seed"] = radii.SEED
    data["hashes"] = {k: mitres.digest(v) for k, v in outputs.items()}
    data["hashes"]["inputs"] = mitres.digest(row[1] for row in rows)
    args.output.write_text(json.dumps(data, indent=2, sort_keys=True)+"\n")
    print(data["groups"], data["orientation_misses"])


if __name__ == "__main__":
    main()
