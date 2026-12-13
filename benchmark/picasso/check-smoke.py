"""Run the macOS smoke profile and require both API execution and complete pixel matrices."""

from __future__ import annotations

import argparse
import collections
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from smoke_matrix import MODULE, required_matrix

ROOT = Path(__file__).resolve().parents[2]
PROGRAMS = {
    "cpu": ("picasso_tests",),
    "platform": ("picasso_platform_tests",),
    "metal": ("picasso-xpu-tests",),
    "external": ("picasso-xpu-metal-host",),
    "matrix": ("picasso-xpu-smoke", "--exact"),
    "trace": ("picasso-xpu-scenes", "--complex", "--seed", "4416", "--count", "96", "--trace", "--exact"),
}
FEATURES = ("CORE_VIDEO", "FILE_IO", "FONTS", "GLM", "IMAGE_LOAD", "SVG", "XPU")


def verify_matrix(path: Path) -> int:
    """Reject skipped or duplicated tuples, blank submissions and non-exact readbacks."""
    actual = set()
    with path.open() as stream:
        for row in csv.DictReader(stream):
            key = tuple(row[field] for field in ("family", "variant", "operation", "mode"))
            unchanged = key[:2] == ("blend", "destination")
            if (row["result"] != "pass" or int(row["peak"]) or key in actual
                    or (int(row["changed"]) == 0) != unchanged):
                raise ValueError(f"Bad smoke result {row}")
            actual.add(key)
    expected = required_matrix()
    if actual != expected:
        raise ValueError(f"Missing {sorted(expected - actual)[:6]}, unexpected {sorted(actual - expected)[:6]}")
    return len(actual)


def scene_rows(path: Path, seed: int, count: int, *, trace: bool) -> list[dict[str, str]]:
    """Check every expected seed and step, including pixels that later draws may hide."""
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    stride = 32 if trace else 1
    if len(rows) != count * stride:
        raise ValueError(f"Incomplete scene results in {path}")
    for index, row in enumerate(rows):
        if (int(row["seed"]) != seed + index // stride or int(row["step"]) != (index % 32 if trace else 31)
                or any(int(row[k]) for k in ("changed", "over1", "over16", "peak", "sum"))
                or not re.fullmatch("[0-9a-f]{16}", row["cpu"]) or row["cpu"] != row["gpu"]):
            raise ValueError(f"Trace divergence {row}")
    return rows


def verify_trace(path: Path) -> int:
    """Require all declared scene recipes, including the translated half-coverage regression."""
    rows = scene_rows(path, 4416, 96, trace=True)
    header = (Path(__file__).parent / "xpu/scene-step.h").read_text()
    recipes = re.search(r"names_\s*\{(.*?)\};", header, re.S)
    if not recipes or {r["kind"] for r in rows} != set(re.findall(r'"([\w-]+)"', recipes[1])):
        raise ValueError("Incomplete scene recipe coverage")
    if rows[(4434 - 4416) * 32 + 29]["kind"] != "path":
        raise ValueError("Missing translated half-coverage case")
    return len(rows)


def extended_scenes(binaries: Path, report: Path, scratch: Path) -> int:
    """Compare batched frames, live steps, isolated steps and the short regression run."""
    runs = {}
    for name, count, args in (("frames", 10005, []), ("steps", 1000, ["--trace"]),
                              ("isolated", 256, ["--isolated"])):
        path = report / (name + ".csv")
        command = [binaries / "picasso-xpu-scenes", "--complex", "--exact", "--seed", "3000",
                   "--count", str(count), *args]
        with path.open("w") as stream, path.with_suffix(".log").open("w") as log:
            subprocess.run(command, stdout=stream, stderr=log, check=True,
                           env=dict(os.environ, LLVM_PROFILE_FILE=str(scratch / (name + ".profraw"))))
        runs[name] = scene_rows(path, 3000, count, trace=bool(args))
    frames, steps, isolated = runs["frames"], runs["steps"], runs["isolated"]
    trace = scene_rows(report / "trace.csv", 4416, 96, trace=True)
    if frames[:1000] != steps[31::32] or isolated != steps[:len(isolated)]:
        raise ValueError("Batched, traced and isolated replays disagree")
    if trace[31::32] != frames[1416:1512]:
        raise ValueError("Short regression replay differs from the extended run")
    distinct = len({row["cpu"] for row in frames})
    if distinct < 10000:
        raise ValueError(f"Only {distinct} different final frame hashes")
    return distinct


def public_api(glm: Path):
    """Extract the non-implicit public callable definitions exposed by the umbrella header."""
    command = ["xcrun", "clang++", "-std=c++20", "-x", "c++", "-fsyntax-only",
               "-isystem", str(glm), *["-DXOS_PICASSO_HAS_" + flag for flag in FEATURES],
               "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=XOS::Picasso",
               str(MODULE / "picasso.h")]
    text = subprocess.check_output(command, text=True, cwd=ROOT)
    decoder = json.JSONDecoder()
    pos = 0
    while pos < len(text):
        node, pos = decoder.raw_decode(text, pos)
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if node["kind"] != "NamespaceDecl" or node["name"] != "Picasso":
            continue
        for entry in node.get("inner", []):
            if entry["kind"] == "FunctionDecl":
                yield "Picasso", entry
            elif entry["kind"] == "FunctionTemplateDecl":
                # Match each overloaded function template by its source extent.
                for item in entry["inner"]:
                    if item["kind"] == "FunctionDecl":
                        item["template_file"] = Path(node["loc"]["file"]).resolve()
                        yield "Picasso", item
                        break
            elif entry["kind"] == "CXXRecordDecl" and entry.get("completeDefinition"):
                public = entry["tagUsed"] == "struct"
                for item in entry["inner"]:
                    if item["kind"] == "AccessSpecDecl":
                        public = item["access"] == "public"
                    if not public or item["kind"] not in (
                        "CXXMethodDecl", "CXXConstructorDecl", "CXXDestructorDecl"
                    ):
                        continue
                    if not any(item.get(k) for k in ("isImplicit", "explicitlyDeleted", "pure", "explicitlyDefaulted")):
                        yield entry["name"], item


def run_instrumented(binaries: Path, report: Path, scratch: Path):
    """Run fresh tests and read each binary against its own profile before combining hits."""
    hits = collections.defaultdict(set)
    lines = collections.defaultdict(set)
    failures = []
    for name, (program, *args) in PROGRAMS.items():
        binary = binaries / program
        profile = scratch / (name + ".profraw")
        merged = profile.with_suffix(".profdata")
        log = report / (name + ".log")
        with log.open("w") as stderr:
            if name in ("matrix", "trace"):
                with (report / (name + ".csv")).open("w") as stream:
                    result = subprocess.run([binary, *args], stdout=stream, stderr=stderr,
                                            env=dict(os.environ, LLVM_PROFILE_FILE=str(profile)))
                    # Preserve the coverage evidence even when the pixel gate fails.
                    if result.returncode:
                        failures.append((name, result.returncode))
            else:
                subprocess.run([binary, *args], stdout=stderr, stderr=stderr, check=True,
                               env=dict(os.environ, LLVM_PROFILE_FILE=str(profile)))
        if not profile.exists() or not profile.stat().st_size:
            raise ValueError(f"Missing instrumentation in {binary}")
        subprocess.run(["xcrun", "llvm-profdata", "merge", "-sparse", profile, "-o", merged], check=True)
        coverage = json.loads(subprocess.check_output([
            "xcrun", "llvm-cov", "export", binary, "-instr-profile=" + str(merged),
            "-ignore-filename-regex=/(benchmark|Applications|include)/",
        ]))
        for unit in coverage["data"]:
            for function in unit["functions"]:
                if function["count"] <= 0 or "Picasso" not in function["name"]:
                    continue
                hits[function["name"]].add(name)
                for start, _, end, _, count, file_id, _, kind in function["regions"]:
                    if count and kind == 0:
                        path = Path(function["filenames"][file_id]).resolve()
                        lines[path, start, end].add(name)
    return hits, lines, failures


def verify_public_api(glm: Path, report: Path, hits, lines) -> int:
    """Resolve overloads by exact ABI symbol, including base and complete object variants."""
    rows = []
    for owner, item in public_api(glm):
        if "template_file" in item:
            body = next(child for child in item["inner"] if child["kind"] == "CompoundStmt")
            extent = body["range"]
            # Clang omits repeated line numbers but always provides byte offsets.
            file = item["template_file"]
            source = file.read_bytes()
            first = source.count(b"\n", 0, extent["begin"]["offset"]) + 1
            last = source.count(b"\n", 0, extent["end"]["offset"]) + 1
            cases = lines[file, first, last]
        else:
            # Mach-O prepends an extra underscore. LLVM coverage records the Itanium name.
            symbol = item["mangledName"].removeprefix("_")
            cases = set(hits[symbol])
            if item["kind"] in ("CXXConstructorDecl", "CXXDestructorDecl"):
                cases |= hits[re.sub(r"([CD])1E", r"\g<1>2E", symbol, count=1)]
        rows.append((owner, item["name"], item["type"]["qualType"], "|".join(sorted(cases))))
    with (report / "public-api.csv").open("w") as stream:
        writer = csv.writer(stream)
        writer.writerow(("owner", "method", "signature", "executed_suites"))
        writer.writerows(sorted(rows))
    missing = [row[:3] for row in rows if not row[3]]
    if missing or not rows:
        raise ValueError(f"Public calls missing {len(missing)}/{len(rows)} {missing[:10]}")
    return len(rows)


def main() -> None:
    """Write a bounded macOS smoke report, failing closed on missing coverage or pixels."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, required=True)
    parser.add_argument("--report-dir", type=Path, required=True)
    parser.add_argument("--glm-include", type=Path, required=True)
    parser.add_argument("--extended", action="store_true", help="also validate 10,000 distinct final frames")
    args = parser.parse_args()
    report = args.report_dir.resolve()
    report.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="picasso-smoke-") as folder:
        binaries = args.bin_dir.resolve()
        hits, lines, failures = run_instrumented(binaries, report, Path(folder))
        calls = verify_public_api(args.glm_include.resolve(), report, hits, lines)
        print(f"public_api_executed={calls}/{calls}")
        count = verify_matrix(report / "matrix.csv")
        for name in ("metal", "external"):
            device_log = (report / f"{name}.log").read_text().splitlines()
            if name == "external" and sum(line.startswith("pipeline_cache=5 ")
                                          for line in device_log) != 1:
                raise ValueError("Missing host pipeline reuse and eviction checks")
            for expected in ("backend_isolation=passed", "aligned_sources=96 peak=0",
                             "layer_operators=232 peak=0",
                             "sample_operators=232 peak=0", "solid_operators=232 peak=0",
                             "clipped_damage=1 peak=0", "shared_filters=60 peak=0",
                             "transformed_paints=54 peak=0", "filter_chains=64 peak=0"):
                if device_log.count(expected) != 1:
                    raise ValueError(f"Expected {expected} on {name}")
            if device_log.count("layer_halo=163 peak=0") != 1:
                raise ValueError(f"Incomplete translated layer checks on {name}")
            if device_log.count("blur_strips=210 peak=0") != 1:
                raise ValueError(f"Incomplete strip window checks on {name}")
            if device_log.count("backdrop_inputs=174 peak=0") != 1:
                raise ValueError(f"Incomplete backdrop input checks on {name}")
            if device_log.count("backdrop_crops=24 peak=0") != 1:
                raise ValueError(f"Incomplete backdrop crop checks on {name}")
            if device_log.count("queued_layers=96 batches=8 peak=0") != 1:
                raise ValueError(f"Incomplete queued layer checks on {name}")
            if device_log.count("rectangle_blur=50 peak=0") != 1:
                raise ValueError(f"Incomplete rectangle blur checks on {name}")
            if device_log.count("layer_sampling=40 peak=0") != 1:
                raise ValueError(f"Incomplete layer sampling checks on {name}")
        samples = 513 * sum(range(1, 257))
        matrix_log = (report / "matrix.log").read_text().splitlines()
        if f"saturate_samples={256**3}" not in matrix_log:
            raise ValueError("Incomplete Saturate coverage sweep")
        if f"artistic_samples={7 * 4 * 256**2} errors=0" not in matrix_log:
            raise ValueError("Incomplete or divergent artistic blend grid")
        if f"gradient_samples={28 * 137 * 97} errors=0" not in matrix_log:
            raise ValueError("Incomplete or divergent gradient boundary checks")
        if f"pattern_samples={32 * 137 * 97}" not in matrix_log:
            raise ValueError("Incomplete or divergent pattern tap checks")
        if f"contrast_samples={4 * sum(range(1, 257))} errors=0" not in matrix_log:
            raise ValueError("Incomplete or divergent contrast checks")
        if f"opacity_samples={samples}" not in matrix_log:
            raise ValueError("Incomplete layer opacity sweep")
        steps = verify_trace(report / "trace.csv")
        if failures:
            raise ValueError(f"Failed smoke executables {failures}")
        if args.extended:
            distinct = extended_scenes(binaries, report, Path(folder))
            print(f"complex_frames=10005 distinct={distinct} live_steps=32000 isolated_steps=8192")
    print(f"public_api={calls}/{calls} matrix={count}/{count} opacity_samples={samples} "
          f"saturate_samples={256**3} trace_steps={steps} channel_limit=0")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
