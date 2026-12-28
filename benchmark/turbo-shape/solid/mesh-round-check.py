"""Cross-check shell nesting, circular reconstruction thresholds and trimmed sections."""

from collections import Counter
from pathlib import Path
import argparse
import csv
import hashlib
import math
import runpy
import subprocess


MESH = runpy.run_path(str(Path(__file__).with_name("mesh-fit-check.py")))
PROFILES = runpy.run_path(str(Path(__file__).with_name("mesh-profile-check.py")))


def fixtures(base_only=False):
    """Use the same 32 rounds, then probe both sides of the circle sagitta cutoff."""
    for row in MESH["cases"](32):
        name, op = row[:2]
        if op == "C" and (name.startswith(("round-", "nested-")) or
                          name in ("through-bore", "inward-cavity", "oriented-island")):
            yield row
    if base_only:
        return
    for n in (8, 11, 12, 13, 16, 24, 32, 64, 128):
        profile = [(4*math.cos(i*math.tau/n), 4*math.sin(i*math.tau/n)) for i in range(n)]
        for bore in (False, True):
            p, f = MESH["tube"](n, 14) if bore else MESH["prism"](profile, 14)
            size = math.hypot(*(max(v)-min(v) for v in zip(*p)))
            sag = 4*(1-math.cos(math.pi/n))
            threshold = sag + size*1e-6
            for tol in (sag*.99999, threshold-1e-8, threshold+1e-8, sag*1.1, .9):
                yield ("through-bore" if bore else f"round-{n}", "C", tol, p, f)


def require(condition, case):
    if not condition:
        raise ValueError(case)


def compare_vertices(original, local, case):
    """Match each SolidCore corner exactly once, allowing local retained inner shells."""
    available = list(zip(local[::3], local[1::3], local[2::3]))
    peak = 0.
    for point in zip(original[::3], original[1::3], original[2::3]):
        candidates = [(distance, j) for j, other in enumerate(available)
                      if (distance := math.dist(point, other)) < 1e-8]
        require(len(candidates) == 1, (case, "corner", point, candidates))
        distance, index = candidates[0]
        available.pop(index)
        peak = max(peak, distance)
    return peak


def audit(requests, reference, native, profiles, csv_path):
    """Check each mass independently of the original signed source volume."""
    stats = Counter()
    peaks = Counter()
    report = []
    require(len(requests) == len(reference) == len(native), "short replay")
    for i, ((name, _, tol, p, _), original, result) in enumerate(zip(requests, reference, native)):
        source, actual = original.split(), result.split()
        state, record = MESH["tokens"](original, i)
        require(state in ("Analytic", "Faceted") and record[0] == 1, (i, state))
        require(i == int(actual[0]), i)
        values = list(map(float, actual))
        require(all(map(math.isfinite, values)), i)
        v, e, f, chi, walls = map(int, actual[1:6])
        area, volume, vertex, face, display, section = values[6:12]
        count = int(actual[12])
        depths = sorted(map(int, actual[13:13+count]))
        xyz = values[13+count:]
        dimensions = [max(c)-min(c) for c in zip(*p)]
        require(depths == list(range(count)) and len(xyz) == 3*v, (i, depths))
        require(0 <= vertex < 1e-8 and 0 <= face <= tol+1e-9, (i, vertex, face))
        require(0 <= display < .01 and 0 <= section < 1e-8, (i, display, section))
        require(min(area, volume, *record[4:6]) > 0, i)
        for key, value in zip(("vertex", "face", "display_relative", "section"),
                              (vertex, face, display, section)):
            peaks[key] = max(peaks[key], value)
        top = tuple(map(int, source[3:6]))
        source_area, source_volume = record[4:6]
        if i in profiles:
            expected_area = source_area
            expected_volume = source_volume
            require(count == 1 and top == (v, e, f), (i, top, (v, e, f)))
            require(chi == (0 if name.startswith("plate-") else 2), i)
            local = [1, v, e, f, area, volume, *xyz]
            for key, data in (("profile_measure", local), ("source_profile_measure", record)):
                error, _, _ = PROFILES["measure"](requests[i], data, profiles[i])
                require(error <= 1e-8, (i, key, error))
                peaks[key] = max(peaks[key], error)
            stats["profiles"] += 1
        elif name.startswith("nested-") or name in ("inward-cavity", "oriented-island"):
            parts = len(p)//8
            require(count == parts and chi == 2*count and (v, e, f) == (8*parts, 12*parts, 6*parts), i)
            a, b, h = dimensions
            full = a*b*h
            factors = [1, .6, .2][:parts]
            outside = 2*(a*b+a*h+b*h)
            expected_area = outside*sum(x*x for x in factors)
            expected_volume = full*sum((-1)**j*x**3 for j, x in enumerate(factors))
            merged = False
            if name.startswith("nested-"):
                signed = full*sum(x**3 for x in factors)
                merged = abs(signed-full) <= 4*tol*sum(x*x for x in dimensions)
                require(math.isclose(source_volume, full if merged else signed, rel_tol=1e-9), i)
                stats["nested_union" if merged else "nested_additive"] += 1
            else:
                require(math.isclose(source_volume, expected_volume, rel_tol=1e-9), i)
                stats["oriented"] += 1
            require(top == ((8, 12, 6) if merged else (v, e, f)), (i, "union gate"))
            require(math.isclose(source_area, outside if merged else expected_area, rel_tol=1e-9), i)
        else:
            bore = name == "through-bore"
            n = len(p)//(4 if bore else 2)
            size = math.hypot(*dimensions)
            epsilon = max(1e-9, min(tol*.01, max(1., size)*1e-7))
            circle = lambda r: n >= 12 and r*(1-math.cos(math.pi/n))+10*epsilon <= tol
            outer, inner = circle(4), bore and circle(2)
            mixed = inner and not outer
            require(count == 1 and chi == (0 if bore else 2), i)
            h = dimensions[2]
            factor = math.pi/n
            def measure(radius, rounded):
                a = math.pi if rounded else n*math.sin(2*factor)/2
                l = math.pi if rounded else n*math.sin(factor)
                return a*radius**2, 2*l*radius
            a, l = measure(4, outer)
            b, k = measure(2 if bore else 0, inner)
            expected_area = 2*(a-b)+(l+k)*h
            expected_volume = (a-b)*h
            expected_gap = (4 if outer else 2 if inner else 0)*(1-math.cos(factor))
            require(abs(face-expected_gap) < 1e-8 and face <= tol+1e-9, (i, face, expected_gap))
            if mixed:
                require(top == (2*n+2, 3*n+3, n+3) == (v,e,f), i)
                stats["mixed"] += 1
            else:
                require(top == (v,e,f), (i, top, (v,e,f)))
                require(walls == int(outer)+int(inner), i)
                if outer:
                    raw = list(map(float, source[8:]))
                    require(len(raw) == len(xyz), i)
                    phase = max(abs(x-y) for x,y in zip(xyz, raw))
                    peaks["ordered_phase"] = max(peaks["ordered_phase"], phase)
                    require(phase < 1e-8, i)
                stats["round" if outer else "polygon"] += 1
            require(math.isclose(source_area, area, rel_tol=1e-8) and
                    math.isclose(source_volume, volume, rel_tol=1e-8), i)
        require(math.isclose(area, expected_area, rel_tol=1e-8)
                and math.isclose(volume, expected_volume, rel_tol=1e-8), i)
        peaks["corner"] = max(peaks["corner"], compare_vertices(record[6:], xyz, i))
        volume_error = abs(volume/expected_volume-1)
        area_error = abs(area/expected_area-1)
        peaks["volume_relative"] = max(peaks["volume_relative"], volume_error)
        peaks["area_relative"] = max(peaks["area_relative"], area_error)
        report.append((i, name, tol, "/".join(source[3:6]), f"{v}/{e}/{f}", chi,
                       source_volume, volume, expected_volume, volume_error, area_error,
                       vertex, face, display, section))
    print(f"checked={len(requests)}", dict(stats))
    print("maxima", dict(peaks))
    if csv_path:
        with csv_path.open("w", newline="") as file:
            writer = csv.writer(file, lineterminator="\n")
            writer.writerow(("id", "scenario", "tolerance", "source_counts",
                             "native_counts", "euler", "source_volume", "native_volume",
                             "expected_volume", "volume_relative", "area_relative",
                             "vertex_distance", "face_sample_distance",
                             "render_volume_relative", "round_section_distance"))
            writer.writerows(report)


def translated_slot(driver):
    """Keep the cap-center failure in the default run without changing the reference stream."""
    row, goal = next(case for case in PROFILES["cases"](1, start=102) if case[0][0] == "slot-high")
    reply = subprocess.check_output([driver], input=MESH["encode"]([row]).encode())
    values = list(map(float, reply.split()))
    i, v, e, f, chi, _, area, volume, vertex, face, display, _, count, depth, *xyz = values
    require((i, chi, count, depth) == (0, 2, 1, 0) and len(xyz) == 3*v, "slot topology")
    require(vertex < 1e-8 and face <= row[2] + 1e-9 and display < .01, "slot cap distance")
    error, _, _ = PROFILES["measure"](row, [1, v, e, f, area, volume, *xyz], goal)
    require(error <= 1e-8, "slot mass")
    print(f"translated slot sample distance={face:.9g} tolerance={row[2]:.9g}")


def main():
    """Replay one source and one native driver on the exact same request sequence."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Rust driver or previously recorded .ref")
    parser.add_argument("native", type=Path)
    parser.add_argument("save", type=Path, nargs="?", help="save fresh reference output")
    parser.add_argument("--jobs", type=int, default=1, help="parallel reference drivers")
    parser.add_argument("--csv", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--base", action="store_true", help="original 32 rounds")
    group.add_argument("--round-only", action="store_true", help="omit the mixed profiles")
    group.add_argument("--profiles", type=int, metavar="ROUNDS",
                       help="only mixed profiles, including the translated slot at round 103")
    args = parser.parse_args()
    if args.profiles is not None and args.profiles < 1:
        parser.error("profile rounds must be positive")

    rows = [] if args.profiles else list(fixtures(args.base))
    profiles = {}
    if not args.base and not args.round_only:
        for row, goal in PROFILES["cases"](args.profiles or 16):
            profiles[len(rows)] = goal
            rows.append(row)
    expected = 256 if args.base else 346 if args.round_only else 538
    if args.profiles:
        expected = 12 * args.profiles
    require(len(rows) == expected, ("fixture count", len(rows), expected))
    data = MESH["encode"](rows).encode()
    if args.source.suffix == ".ref":
        if args.save:
            parser.error("save requires the Rust driver")
        ref = args.source.read_bytes()
    else:
        ref = MESH["reference"](args.source, data, args.jobs)
        if args.save:
            args.save.write_bytes(ref)
    native = subprocess.check_output([args.native.resolve()], input=data)
    for name, raw in (("input", data), ("source", ref), ("native", native)):
        print(f"{name} sha256={hashlib.sha256(raw).hexdigest()}")
    audit(rows, ref.decode().splitlines(), native.decode().splitlines(), profiles, args.csv)
    if profiles and not args.profiles:
        translated_slot(args.native.resolve())


if __name__ == "__main__":
    main()
