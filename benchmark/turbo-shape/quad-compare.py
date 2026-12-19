"""Compare quad remeshers on identical files. Exit unsuccessfully for any unproven win."""

import argparse
import csv
import hashlib
import math
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

TOOLS = ("instant", "quadriflow", "autoremesher")
METRICS = ("peak", "rms", "edge_cv", "area_cv", "angle_rms_deg", "irregular",
           "short_edges", "turn_rms_deg", "crease_loss")
LARGER = ("min_jacobian", "run_mean")
FIELDS = (
    "case seed id mode input_sha256 triangles budget producer request status elapsed_ms faces "
    "quads vertices closed intersections solid topology valid forward reverse peak rms "
    "volume_delta edge_cv area_cv angle_rms_deg min_jacobian irregular runs cycles short_edges "
    "run_mean turn_rms_deg features crease_loss verdict behind"
).split()


def run(args, directory, timeout, *, read=False):
    """Limit each process separately. An absent file or timeout is not a measurement."""
    start = time.perf_counter()
    try:
        result = subprocess.run(
            [str(arg) for arg in args], cwd=directory, timeout=timeout, check=False,
            stdout=subprocess.PIPE if read else subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, text=True, errors="replace",
        )
    except subprocess.TimeoutExpired:
        return "timeout", {}, ""
    elapsed = round((time.perf_counter() - start) * 1000, 3)
    data = dict(item.split("=", 1) for item in (result.stdout or "").split() if "=" in item)
    status = "ok" if result.returncode == 0 else f"exit_{result.returncode}"
    return status, data, elapsed


def compare(ours, other):
    """Require strict improvement without regression at comparable output density."""
    if ours.get("status") != "ok" or ours.get("valid") != "1":
        return "ts_invalid", ""
    if int(ours["faces"]) > int(ours["budget"]):
        return "over_budget", ""
    if other.get("status") != "ok":
        return "missing", ""
    fields = list(METRICS)
    if other.get("solid") == "1":
        fields.append("volume_delta")
    values = [(key, abs(float(ours[key])), abs(float(other[key]))) for key in fields]
    if not all(math.isfinite(a) and math.isfinite(b) for _, a, b in values):
        return "invalid_metric", ""
    behind = [key for key, a, b in values if a > b + 1.e-7]
    for key in LARGER:
        a, b = float(ours[key]), float(other[key])
        if not math.isfinite(a) or not math.isfinite(b):
            return "invalid_metric", ""
        if a + 1.e-7 < b:
            behind.append(key)
    issues = "|".join(behind)
    if abs(int(other["faces"]) - int(ours["faces"])) > .10 * int(ours["faces"]):
        return "density_mismatch", issues
    if other.get("valid") != "1":
        return "reference_invalid", issues
    if behind:
        return "behind", issues
    better = any(a + 1.e-7 < b for _, a, b in values)
    better |= any(float(ours[k]) > float(other[k]) + 1.e-7 for k in LARGER)
    return ("win" if better else "tie"), issues


def measure(args, folder, name, requested, status, elapsed, meta):
    """Reload all output files with the same mesh evaluator, including TS."""
    row = dict(meta, producer=name, request=requested, status=status, elapsed_ms=elapsed)
    path = folder / f"{name}.obj"
    if status != "ok":
        return row
    if not path.is_file() or path.stat().st_size == 0:
        row["status"] = "empty"
        return row
    status, data, _ = run(
        [args.evaluate, "input.obj", path], folder, args.timeout, read=True
    )
    if status != "ok" or "valid" not in data:
        row["status"] = "evaluation_" + status
    else:
        row.update(data)
    return row


def reference(args, name, folder, meta, ours):
    """Keep the literal request and all calibration runs. Select only by face count."""
    target = int(ours.get("faces", meta["budget"]))
    request = int(meta["budget"])
    rows = []
    for _ in range(args.attempts):
        output = folder / f"{name}.obj"
        output.unlink(missing_ok=True)
        if name == "instant":
            cmd = [args.instant, "-d", "-r", 4, "-p", 4, "-f", request, "-o", output, "input.obj"]
        elif name == "quadriflow":
            cmd = [args.quadriflow, "-i", "input.obj", "-o", output, "-f", request]
        else:
            cmd = [args.autoremesher, "input.obj", output, request]
        status, _, elapsed = run(cmd, folder, args.timeout)
        row = measure(args, folder, name, request, status, elapsed, meta)
        count = int(row.get("faces", 0))
        if args.keep and count and all(
            not old.get("faces") or abs(count - target) < abs(int(old["faces"]) - target)
            for old in rows
        ):
            shutil.copyfile(output, args.keep / output.name)
        rows.append(row)
        if count <= 0 or abs(count - target) <= .05 * target:
            break
        request = max(1, min(8 * target, round(request * target / count)))
        if any(r["request"] == request for r in rows):
            break
    selected = min(rows, key=lambda r: abs(int(r.get("faces", 0)) - target)
                   if r.get("faces") else math.inf)
    for row in rows:
        row["verdict"] = "calibration"
    selected["verdict"], selected["behind"] = compare(ours, selected)
    return rows, selected["verdict"] == "win"


def exercise(args, folder, case, seed, index, mode, writer):
    """Run all producers in one private directory, using exactly one source OBJ."""
    kind = "file" if args.model else args.suite
    status, data, elapsed = run(
        [args.sample, kind, args.model or seed, index, mode, folder, args.scan or "default"],
        folder, args.timeout, read=True,
    )
    source = folder / "input.obj"
    digest = ""
    if source.is_file():
        with source.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
    meta = dict(case=case, seed=seed, id=index, mode=mode, input_sha256=digest,
                triangles=data.get("triangles", ""), budget=data.get("budget", 0))
    ours = measure(args, folder, "ts", mode, status, elapsed, meta)
    if args.keep:
        for path in (source, folder / "ts.obj"):
            if path.is_file():
                shutil.copyfile(path, args.keep / path.name)
    rows = []
    passed = []
    for name in TOOLS:
        if not source.exists() or not int(meta["budget"]):
            rows.append(dict(meta, producer=name, status="no_input_or_budget", verdict="missing"))
            passed.append(False)
            continue
        batch, success = reference(args, name, folder, meta, ours)
        rows.extend(batch)
        passed.append(success)
    ours["verdict"] = "win" if all(passed) else "not_proven"
    writer.writerows([ours, *rows])
    return all(passed)


def main():
    """Apply the same three-way gate to generated, pressure and imported fixtures."""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("sample", "evaluate", *TOOLS):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--suite", choices=["generated", "large"], default="generated")
    parser.add_argument("--model", type=Path)
    parser.add_argument("--keep", type=Path, help="New directory for one case and its nearest results")
    parser.add_argument("--seed", type=int)
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--count", type=int, default=1)
    parser.add_argument("--budget", help="fixture, auto, or a positive integer")
    parser.add_argument("--scan", type=float, help="Relax sharp-edge detection, absolute tolerance")
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--attempts", type=int, default=3)
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    for name in ("sample", "evaluate", *TOOLS):
        tool = getattr(args, name).resolve(strict=True)
        if not tool.is_file():
            parser.error(f"Missing command {tool}")
        setattr(args, name, tool)
    if args.model:
        args.model = args.model.resolve(strict=True)
    if args.first < 0 or min(args.count, args.timeout, args.attempts) <= 0:
        parser.error("Invalid range, timeout or number of attempts")
    if args.model and args.count != 1:
        parser.error("Use one case for file input")
    if args.scan is not None and (not math.isfinite(args.scan) or args.scan <= 0):
        parser.error("Scan tolerance must be positive")
    seed = args.seed if args.seed is not None else (724933 if args.suite == "large" else 20261218)
    mode = args.budget or ("auto" if args.model else "fixture")
    if ((mode == "fixture" and args.model) or
            (mode not in ("auto", "fixture") and (not mode.isdecimal() or int(mode) <= 0))):
        parser.error("Invalid face budget")
    if args.keep:
        if args.count != 1:
            parser.error("Keep requires a single case")
        args.keep.mkdir()
    passed = 0
    with args.report.open("x", newline="") as output:
        writer = csv.DictWriter(output, FIELDS, lineterminator="\n")
        writer.writeheader()
        for index in range(args.first, args.first + args.count):
            case = args.model.name if args.model else args.suite
            with tempfile.TemporaryDirectory(prefix="quad-compare-") as temp:
                passed += exercise(args, Path(temp), case, seed, index, mode, writer)
            output.flush()
    print(f"Proven wins against all three references {passed}/{args.count}")
    return 0 if passed == args.count else 1


if __name__ == "__main__":
    sys.exit(main())
