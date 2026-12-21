"""Large reproducible polygon and segment workloads for the independent drivers."""

from array import array
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
import argparse
import csv
import hashlib
import math
import os
from pathlib import Path
import random
from statistics import median
import struct
import subprocess
import sys
import tempfile
import time

from compare import OPS, RULES, box, build

FAMILIES = ("ellipse", "waves", "radial", "teeth", "ribbon", "spiral", "annuli",
            "islands", "holes", "overlap", "tiles", "crossing", "walk", "segments",
            "lines", "spikes", "collinear", "large", "triangles", "tangent")
JOINS = ("SQUARE", "BEVEL", "ROUND", "MITER")
ENDS = ("POLYGON", "JOINED", "BUTT", "SQUARE", "ROUND")
FIELDS = ("id", "family", "seed", "subject_edges", "mask_edges", "subjects", "masks",
          "open_lines", "operation", "rule", "delta", "end", "rounds", "status",
          "reference_points", "candidate_points", "reference_paths", "candidate_paths",
          "reference_ms", "candidate_ms", "speedup", "reference_peak_mib", "candidate_peak_mib",
          "reference_samples_ns", "candidate_samples_ns", "detail")


def ellipse(n, x, y, rx, ry, phase, rng=None, waves=0):
    """Sample a strictly ordered contour, optionally perturbing each radial distance."""
    def point(i):
        angle = phase + math.tau*i/n
        factor = 1
        if waves:
            factor += 0.24*math.sin(waves*angle) + 0.09*math.cos((waves+7)*angle)
        if rng:
            factor *= rng.uniform(0.89, 1.09)
        return x+round(rx*factor*math.cos(angle)), y+round(ry*factor*math.sin(angle))
    return [point(i) for i in range(n)]


def cells(count, step=24000):
    """Serpentine order keeps segments between adjacent cells local."""
    width = math.ceil(math.sqrt(count))
    for i in range(count):
        row, col = divmod(i, width)
        if row%2:
            col = width-1-col
        yield (2*col-width+1)*step//2, (2*row-width+1)*step//2


def geometry(kind, n, rng):
    """Build one operand. Grid cells use disjoint coordinate ranges for local tangles."""
    x = rng.randint(-250000, 250000)
    y = rng.randint(-220000, 220000)
    phase = rng.random()
    if kind in ("ellipse", "radial", "waves", "large"):
        if kind == "large":
            x += 10**14
            y -= 10**14
        return [ellipse(n, x, y, rng.randint(1670000, 2380000), rng.randint(1630000, 2350000),
                        phase, rng if kind == "radial" else None,
                        rng.randint(12, 63) if kind in ("waves", "large") else 0)]
    if kind == "spiral":
        turns = round(math.sqrt(n)/3)
        def spiral(i, outer):
            a = phase+math.tau*turns*i/(n//2)
            radius = 100000 + (i+outer*n/(4*turns))*3600000/n
            return x+round(radius*math.cos(a)), y+round(radius*math.sin(a))
        return [[spiral(i, 1) for i in range(n//2)] +
                [spiral(i, 0) for i in reversed(range(n//2))]]
    if kind == "teeth":
        teeth = n//4
        path = []
        for j in range(teeth):
            left = (j-teeth//2)*800 + x
            low = rng.randint(-950000, -390000)
            high = rng.randint(-120000, 210000)
            path.extend(((left, low), (left+330, low), (left+330, high), (left+800, high)))
        path.extend(((path[-1][0], 600000), (path[0][0], 600000)))
        return [path]
    if kind in ("ribbon", "spikes", "collinear"):
        # Piecewise linear terrain with a noisy return trace.
        count = n//2
        def ridge(i):
            return (i-count//2)*800, round(300000*math.sin(i/29))+rng.randint(-20000, 20000)
        top = [ridge(i) for i in range(count)]
        bottom = [(a, b+rng.randint(15000, 300000)) for a, b in reversed(top)]
        if kind == "spikes":
            for j in range(2, count-2, 7):
                top[j+1] = top[j-1]
        if kind == "collinear":
            for j in range(1, count-3, 5):
                for k in (1, 2):
                    top[j+k] = top[j][0]+800*k, top[j][1]
        return [top+bottom]
    if kind == "annuli":
        result = []
        for cx, cy in cells(n//80):
            for size, radius in [(48, rng.randint(9000, 11100)), (32, rng.randint(3400, 6600))]:
                p = ellipse(size, cx, cy, radius, radius, phase)
                result.append(p if size == 48 else p[::-1])
        return result
    if kind == "islands":
        rings = []
        for cx, cy in cells(n//128):
            radius = rng.randint(9800, 11500)
            for i in range(32):
                r = radius-i*280
                rings.append(box(cx-r, cy-r, 2*r, 2*r)[::(-1)**i])
        return rings
    if kind in ("holes", "overlap", "tangent"):
        number = n//4
        extent = 15000*math.ceil(math.sqrt(number))
        result = [box(-extent, -extent, 2*extent, 2*extent)] if kind == "holes" else []
        for cx, cy in cells(number-len(result)):
            if kind == "holes":
                result.append(box(cx-8800, cy-6500, rng.randrange(9000, 18700),
                                  rng.randrange(8700, 17600))[::-1])
            elif kind == "overlap":
                result.append(box(cx-18000, cy-17500, rng.randint(16000, 46000),
                                  rng.randint(15000, 48000)))
            else:
                result.append(box(cx-12000, cy-12000, 24000, rng.choice([24000, 20000, 18000])))
        return result
    if kind == "triangles":
        return [[(cx-10000, cy+rng.randrange(9000)), (cx+rng.randrange(7000), cy-11000),
                 (cx+10500, cy+rng.randrange(9000))] for cx, cy in cells(math.ceil(n/3))]
    if kind == "global":
        return [[(rng.randint(-1000000, 1000000), rng.randint(-1000000, 1000000))
                 for _ in range(n)]]
    if kind in ("walk", "lines"):
        path = [(0, 0)]
        for i in range(n if kind == "lines" else n-1):
            a, b = path[-1]
            path.append((a+rng.randint(-7300, 7300), b+rng.randint(-7900, 7900)))
        return [path]
    if kind not in ("segments", "tiles", "crossing"):
        raise ValueError(kind)
    # Each endpoint is independently sampled. A closed random walk in each cell
    # yields many crossings without forcing quadratic work across distant cells.
    size = 64 if kind == "crossing" else 32
    result = []
    for cx, cy in cells(n//size):
        def vertex():
            return cx+rng.randint(-11000, 11000), cy+rng.randint(-11000, 11000)
        if kind == "segments":
            result.extend([vertex(), vertex()] for _ in range(size))
        else:
            result.append([vertex() for _ in range(size)])
    return result


def make_case(index, size, seed):
    """Generate both operands from a per-case seed, independent of execution order."""
    kind = FAMILIES[index%len(FAMILIES)] if index >= 0 else "global"
    value = seed + index*104729 + size*11
    rng = random.Random(value)
    a = geometry(kind, size, rng)
    if kind == "large":
        b = geometry(kind, size, rng)
    elif kind in ("tiles", "segments", "triangles", "crossing"):
        b = geometry("tiles", size, rng)
    elif kind in ("waves", "ellipse", "radial", "spiral"):
        b = geometry("waves", size, rng)
    elif kind == "global":
        b = [ellipse(size, 0, 0, 790000, 830000, rng.random())]
    else:
        # Use an independent, wavy, overlapping mask scaled to the subject.
        left = min(x for p in a for x, _ in p)
        right = max(x for p in a for x, _ in p)
        top = min(y for p in a for _, y in p)
        bottom = max(y for p in a for _, y in p)
        b = [ellipse(size, (left+right)//2, (top+bottom)//2, (right-left)*2//5,
                     (bottom-top)*2//5, rng.random(), waves=rng.randint(5, 15))]
    lines = kind in ("segments", "lines")
    fill = (index//len(FAMILIES)+index)%4 if index>=0 else 1
    if fill == 3:
        a, b = [p[::-1] for p in a], [p[::-1] for p in b]
    join = (index//len(FAMILIES)+index//2)%4 if index>=0 else 3
    end = (2+index//len(FAMILIES)%3) if lines else 0
    delta = rng.randint(3, 146)
    if not lines and index%3 == 0:
        delta = -delta
    return kind, value, fill, join, delta, end, ([] if lines else a), b, (a if lines else [])


def audit(indices, size, seed, destination):
    """Count nonzero edges and detect repeated subjects before running either engine."""
    def segments(paths, closed):
        for path in paths:
            for i in range(0 if closed else 1, len(path)):
                if path[i-1] != path[i]:
                    yield path[i-1], path[i]

    seen = {}
    with destination.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(("id", "family", "size", "seed", "subject_nonzero_edges",
                         "mask_nonzero_edges", "normalized_edge_set_sha256"))
        for index in indices:
            kind, value, _, _, _, _, a, b, lines = make_case(index, size, seed)
            paths = a or lines
            x = min(p[0] for path in paths for p in path)
            y = min(p[1] for path in paths for p in path)
            # Translation, order, winding and seam changes preserve this edge multiset.
            edges = []
            for first, last in segments(paths, bool(a)):
                lo, hi = sorted((first, last))
                edges.append((lo[0]-x, lo[1]-y, hi[0]-x, hi[1]-y))
            count = sum(1 for _ in segments(b, True))
            if min(len(edges), count) < size:
                raise ValueError(f"case {index} has fewer than {size} nonzero edges")
            packed = array("q", (v for edge in sorted(edges) for v in edge))
            if sys.byteorder == "big":
                packed.byteswap()
            digest = hashlib.sha256(packed).hexdigest()
            if digest in seen:
                raise ValueError(f"cases {seen[digest]} and {index} repeat a subject")
            seen[digest] = index
            writer.writerow((index, kind, size, value, len(edges), count, digest))


def encode(paths):
    """Native layout is shared only by processes on the same machine."""
    data = array("q", [len(paths)])
    for p in paths:
        data.append(len(p))
        data.extend(v for point in p for v in point)
    return data.tobytes()


def invoke(exe, src, timeout):
    """Use an isolated process so peak RSS and timeout cover a single geometry pair."""
    src.seek(0)
    with tempfile.TemporaryFile() as dest, tempfile.TemporaryFile() as errors:
        proc = subprocess.Popen([exe, "--large"], stdin=src, stdout=dest, stderr=errors)
        deadline = time.monotonic()+timeout
        timed_out = False
        try:
            while True:
                pid, status, usage = os.wait4(proc.pid, os.WNOHANG)
                if pid:
                    proc.returncode = os.waitstatus_to_exitcode(status)
                    break
                if time.monotonic() > deadline:
                    timed_out = True
                    proc.kill()
                time.sleep(.006)
        finally:
            if proc.returncode is None:
                proc.kill()
                proc.wait()
        peak = usage.ru_maxrss/(1024**2 if sys.platform == "darwin" else 1024)
        if proc.returncode:
            errors.seek(0)
            message = "timeout" if timed_out else errors.read(300).decode(errors="replace").strip()
            raise RuntimeError(f"{exe.name} exit {proc.returncode} {message} peak {peak:.1f} MiB")
        dest.seek(0)
        return dest.read(), peak


def decode(data, op_mask, rounds):
    """Split complete results into independent byte strings without changing any coordinates."""
    def number():
        nonlocal offset
        x = struct.unpack_from("=q", data, offset)[0]
        offset += 8
        return x

    offset = 0
    output = {}
    for op in range(5):
        if not (op_mask & (1 << op)):
            continue
        if number() != op:
            raise ValueError("wrong operation in response")
        times = [number() for _ in range(rounds)]
        begin = offset
        paths = vertices = 0
        for _ in range(2):
            count = number()
            if count < 0 or count > (len(data)-offset)//8:
                raise ValueError("corrupt path count")
            paths += count
            for _ in range(count):
                n = number()
                if n < 0 or offset+16*n > len(data):
                    raise ValueError("corrupt output")
                vertices += n
                offset += 16*n
        output[op] = times, data[begin:offset], vertices, paths
    if offset != len(data):
        raise ValueError("unexpected trailing result")
    return output


def canonical(block):
    """Compare seams only for diagnosis. Direction and all intermediate points are retained."""
    data = memoryview(block).cast("q")
    offset = 0
    paths = Counter()
    for channel in range(2):
        count = data[offset]
        offset += 1
        for _ in range(count):
            size = data[offset]
            offset += 1
            p = block[offset*8:(offset+2*size)*8]
            if size and not channel:
                low = min(zip(data[offset:offset+2*size:2], data[offset+1:offset+2*size:2]))
                p = min(p[i*16:]+p[:i*16] for i in range(size)
                        if data[offset+2*i] == low[0] and data[offset+2*i+1] == low[1])
            paths[channel, p] += 1
            offset += 2*size
    return paths


def difference(a, b):
    """Locate the first changed count or coordinate, including path and vertex indices."""
    x, y = memoryview(a).cast("q"), memoryview(b).cast("q")
    i = 0
    for channel in ("closed", "open"):
        if x[i] != y[i]:
            return f"{channel} path count {x[i]} vs {y[i]}"
        count = x[i]
        i += 1
        for path in range(count):
            if x[i] != y[i]:
                return f"{channel} path {path} size {x[i]} vs {y[i]}"
            size = x[i]
            i += 1
            for point in range(size):
                if x[i] != y[i] or x[i+1] != y[i+1]:
                    return f"{channel} path {path} point {point} ({x[i]},{x[i+1]}) vs ({y[i]},{y[i+1]})"
                i += 2
    return "unequal serialization"


def trial(binaries, index, size, seed, rounds, mask, timeout):
    """Compare both raw result channels, preserving all repeated timing samples."""
    kind, value, fill, join, delta, end, a, b, lines = make_case(index, size, seed)
    edges = sum(map(len, a)) + sum(len(p)-1 for p in lines)
    clip_edges = sum(map(len, b))
    if min(edges, clip_edges) < size:
        raise ValueError("fixture below requested size")
    info = dict(id=index, family=kind, seed=value, subject_edges=edges, mask_edges=clip_edges,
                subjects=len(a), masks=len(b), open_lines=len(lines), rounds=rounds)
    results = {}
    try:
        with tempfile.TemporaryFile() as src:
            src.write(struct.pack("=6q", mask, fill, join, delta, end, rounds))
            for paths in (a, b, lines):
                src.write(encode(paths))
            src.flush()
            for i in ((0, 1) if index%2==0 else (1, 0)):
                response, peak = invoke(binaries[i], src, timeout)
                results[i] = decode(response, mask, rounds)
                info[("reference", "candidate")[i]+"_peak_mib"] = round(peak, 3)
                del response
    except (RuntimeError, ValueError, struct.error) as error:
        for op in range(5):
            if mask & (1 << op):
                yield dict(info, operation=OPS[op], status="error", detail=str(error))
        return
    for op in results[0]:
        ref, left, p, u = results[0][op]
        got, right, q, v = results[1][op]
        status = "exact"
        detail = ""
        if left != right:
            status = "order" if canonical(left) == canonical(right) else "different"
            detail = difference(left, right)
        yield dict(info, operation=OPS[op], rule=JOINS[join] if op==4 else RULES[fill],
                   delta=delta if op==4 else 0, end=ENDS[end] if op==4 else "",
                   reference_points=p, candidate_points=q, reference_paths=u, candidate_paths=v,
                   reference_ms=median(ref)/1e6, candidate_ms=median(got)/1e6,
                   speedup=median(ref)/max(1, median(got)), status=status, detail=detail,
                   reference_samples_ns=" ".join(map(str, ref)),
                   candidate_samples_ns=" ".join(map(str, got)))


def evaluate(binaries, indices, size, seed, rounds, mask, timeout, report, jobs=1):
    """Run independent pairs concurrently, leaving the two engines within each pair serial."""
    totals = Counter()

    def measure(index):
        return list(trial(binaries, index, size, seed, rounds, mask, timeout))

    with report.open("w", newline="") as file, ThreadPoolExecutor(jobs) as executor:
        writer = csv.DictWriter(file, fieldnames=FIELDS)
        writer.writeheader()
        batch = [executor.submit(measure, index) for index in indices]
        for task in as_completed(batch):
            rows = task.result()
            index = rows[0]["id"]
            writer.writerows(rows)
            file.flush()
            for r in rows:
                totals[r["status"]] += 1
                if r["status"] == "exact" and r["speedup"] >= 10:
                    totals["10x"] += 1
            print(index, rows[0]["family"], " ".join(
                f"{r['operation']}={r['status']}:{r.get('speedup', 0):.2f}x" for r in rows), flush=True)
            if rows[0]["status"] == "error":
                print(rows[0]["detail"], flush=True)
    print("summary", dict(totals))
    return int(bool(totals["order"] or totals["different"] or totals["error"] or
                    totals["10x"] != totals["exact"]))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--audit", type=Path, help="write nonzero edge counts and subject fingerprints")
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--size", type=int, default=10240)
    parser.add_argument("--seed", type=int, default=741197)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--timeout", type=float, default=360)
    parser.add_argument("--jobs", type=int, default=1, help="concurrent independent geometry pairs")
    parser.add_argument("--ids", type=int, nargs="+", help="replay selected nonnegative case IDs")
    parser.add_argument("--mask", type=int, default=31, help="operation bits 1,2,4,8,16 in driver order")
    parser.add_argument("--global-cross", action="store_true", help="one unpartitioned random polygon")
    args = parser.parse_args()
    if args.size < 1280 or args.size%1280 or min(args.start, args.seed)<0 or args.count < 1:
        parser.error("use a positive multiple of 1280 edges, a nonnegative start and a positive count")
    if not 1 <= args.mask <= 31 or not 1 <= args.rounds <= 99 or args.timeout <= 0:
        parser.error("invalid mask, round count or timeout")
    if args.jobs < 1 or (args.ids and (min(args.ids) < 0 or args.global_cross)):
        parser.error("invalid parallelism or case selection")
    indices = [-1] if args.global_cross else args.ids or range(args.start, args.start+args.count)
    if args.audit:
        if args.audit.resolve() == args.report.resolve():
            parser.error("provide separate input audit and result paths")
        audit(indices, args.size, args.seed, args.audit)
    with tempfile.TemporaryDirectory() as work:
        bins = [build(Path(work), args.source.resolve(), ref) for ref in (True, False)]
        return evaluate(bins, indices, args.size, args.seed, args.rounds,
                        args.mask, args.timeout, args.report, args.jobs)


if __name__ == "__main__":
    raise SystemExit(main())
