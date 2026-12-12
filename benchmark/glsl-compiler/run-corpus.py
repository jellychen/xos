"""Replay local shader files and versioned GLSL fixture archives without running third-party code."""

import argparse
import base64
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path
import re
import subprocess
import zipfile

STAGES = "vert tesc tese geom frag comp rgen rint rahit rchit rmiss rcall task mesh".split()
COLUMNS = "reference frontend spirv glsl hlsl msl cxx javascript binary_comparison slot_comparison layout_comparison error spv_error glsl_error ref_error".split()
VERSION = re.compile(rb"(?m)^[ \t]*#\s*version\s+(\d+)(?:[ \t]+(es))?")
MAIN = re.compile(rb"\b(?:void|vec4|half4|float4)\s+main\s*\(")
EMBEDDED = re.compile(
    rb'R"(?P<tag>\w{0,16})\((?P<cpp>.*?)\)(?P=tag)"'
    rb'|<script\b[^>]*(?:shader|glsl)[^>]*>(?P<html>.*?)</script>'
    rb'|`(?P<js>(?:[^`\\]|\\.)*)`', re.S | re.I
)


QUOTED = re.compile(rb'''"(?:[^"\\\r\n]|\\.)*"|'(?:[^'\\\r\n]|\\.)*' ''', re.X)
JOIN = re.compile(rb"\s*(?:\+\s*)?")
SHADER_TOKEN = re.compile(rb"#version|gl_\w+|\b(?:[iub]?vec[234]|sampler2D|mat[234]|varying|uniform|precision)\b")


def quoted_sources(data):
    """Join adjacent literal strings without evaluating expressions or invoking a host runtime."""
    parts = []
    end = 0
    for token in QUOTED.finditer(data):
        if parts and not JOIN.fullmatch(data, end, token.start()):
            yield b"".join(parts)
            parts.clear()
        value = token[0][1:-1]
        parts.append(re.sub(rb'''\\([nrt"'\\])''',
                            lambda m: {b"n": b"\n", b"r": b"\r", b"t": b"\t"}.get(m[1], m[1]), value))
        end = token.end()
    if parts:
        yield b"".join(parts)


def case(name, data, stage=None, version=110, es=False, kind="standalone", vulkan=False):
    """Keep the source digest, client mode and inferred stage for reproducibility."""
    if stage not in STAGES:
        if re.search(rb"local_size_[xyz]|gl_(?:Global|Local)Invocation|gl_WorkGroup", data):
            stage = "comp"
        elif b"gl_Position" in data or b"gl_VertexID" in data:
            stage = "vert"
        else:
            stage = "frag"
    if not es and not VERSION.search(data) and version == 110:
        version = {"comp": 430, "tesc": 400, "tese": 400, "geom": 150}.get(stage, version)
    if not MAIN.search(data) and kind == "standalone":
        kind = "fragment-or-missing-main"
    return (name, data, stage, version, es, kind, vulkan)


def expand_local(path, data, parents=()):
    """Only inline sibling shader fragments inside the input's own directory."""
    def include(match):
        child = path.parent / match[1].decode("ascii")
        if child in parents or not child.is_file() or child.is_symlink():
            return match[0]
        return expand_local(child, child.read_bytes(), (*parents, path))

    return re.sub(rb'(?m)^[ \t]*#include[ \t]+"([\w.-]+\.glsl)"', include, data)


def sources(path, skipped):
    """Split concatenated Dawn stage outputs and extract literal shader bodies from host files."""
    label = str(path)
    if path.name.startswith("hlsl.") or ".asm." in path.name or "/baseResults/" in label:
        skipped["other language or diagnostic"] += 1
        return
    data = path.read_bytes()
    vulkan = "/vulkan/" in label.lower() or path.name.startswith("spv.")
    stage = path.suffix[1:].lower()
    stage = {"vs": "vert", "vsh": "vert", "fs": "frag", "fsh": "frag"}.get(stage, stage)
    if path.name.endswith(".glsl.h"):
        yield case(label, data, kind="library-chunk")
        return
    if stage not in STAGES and stage != "glsl":
        found = False
        for i, match in enumerate(EMBEDDED.finditer(data)):
            body = match["cpp"] or match["html"] or match["js"] or b""
            if path.name.endswith(".glsl.js") and not MAIN.search(body) and body.strip():
                found = True
                yield case(f"{label}#{i}", body, "vert" if "vert" in path.name else "frag",
                           100, True, "library-chunk")
                continue
            if not MAIN.search(body) or not SHADER_TOKEN.search(body):
                continue
            found = True
            web = bool(match["html"] or match["js"])
            kind = "template" if b"${" in body or b"#include <" in body else "embedded"
            yield case(f"{label}#{i}", body, version=100 if web else 110, es=web, kind=kind, vulkan=vulkan)
        web = path.suffix in {".html", ".htm", ".js", ".ts", ".mjs", ".cjs", ".json"}
        for index, body in enumerate(quoted_sources(data)):
            if not MAIN.search(body) or not SHADER_TOKEN.search(body):
                continue
            found = True
            kind = "quoted" if body.rstrip().endswith(b"}") else "quoted-fragment"
            yield case(f"{label}#literal{index}", body, version=100 if web else 110, es=web,
                       kind=kind, vulkan=vulkan)
        if not found:
            skipped["no embedded GLSL main"] += 1
        return
    if "/dawn/" in label and ".expected." in path.name:
        starts = [m.start() for m in VERSION.finditer(data)]
        if not starts:
            skipped["Dawn log without shader"] += 1
            return
        for index, start in enumerate(starts):
            end = starts[index + 1] if index + 1 < len(starts) else len(data)
            body = data[start:end].split(b"\nError parsing GLSL shader:")[0]
            yield case(f"{label}#{index}", body, kind="Dawn-invalid" if data.startswith(b"SKIP") else "Dawn")
        return
    if path.name.endswith(".vert.glsl"):
        stage = "vert"
    if b'#include "' in data:
        data = expand_local(path, data)
    if b"NXR_TRACE_NATIVE" in data:
        for mode in [0, 1]:
            body = data.replace(b"\n", f"\n#define NXR_TRACE_NATIVE {mode}\n".encode(), 1)
            yield case(f"{label}#{mode}", body, stage, vulkan=vulkan)
        return
    version = 450 if "/sksl/" in label else 110
    yield case(label, data, stage, version, vulkan=vulkan)


def archive_cases(path):
    """Read historical examples in memory without extracting or restoring a deleted directory."""
    with zipfile.ZipFile(path) as archive:
        for entry in json.loads(archive.read("cases.json")):
            source = (base64.b64decode(entry["source_b64"]) if "source_b64" in entry
                      else archive.read("original/" + entry["original"]))
            kind = "CTS-template" if "placeholders" in entry else "archive"
            yield case(entry["id"], source, entry["stage"], entry["fallback"], entry["es"], kind,
                       Path(entry["original"]).name.startswith("spv."))


def manifest_cases(path):
    """Replay cases with explicit source bytes, distinguishing preprocessor-only manifests."""
    for entry in json.loads(path.read_bytes()):
        body = (base64.b64decode(entry["source_b64"]) if "source_b64" in entry
                else entry["source"].encode())
        es = "--es" in entry.get("args", []) or entry.get("profile") == "es"
        kind = entry.get("kind", "preprocess-only" if "stage" not in entry else "manifest")
        yield case(entry["id"], body, entry.get("stage", "vert"),
                   entry.get("default_version", 100 if es else 110), es, kind)


def batch(worker, items, compare=True):
    """Bisect failures to preserve results for neighboring cases after a timeout or crash."""
    stream = bytearray()
    for _, data, stage, version, es, _, vulkan in items:
        stream.extend(f"{STAGES.index(stage)} {version} {int(es)} {int(vulkan)} {len(data)}\n".encode())
        stream.extend(data)
    try:
        result = subprocess.run([worker] if compare else [worker, "--without-reference"], input=stream, capture_output=True, timeout=45)
        lines = [line.decode("utf-8", "replace").split("\t") for line in result.stdout.split(b"\n")[:-1]]
        if result.returncode == 0 and len(lines) == len(items) and all(len(x) == len(COLUMNS) for x in lines):
            return lines
        reason = f"exit {result.returncode} " + result.stderr[:120].decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        reason = "timeout"
    if len(items) == 1 and compare:
        isolated = batch(worker, items, False)
        isolated[0][-1] = "Independent compiler unavailable: " + reason
        return isolated
    if len(items) == 1:
        return [["-", "worker-error", *["-"] * (len(COLUMNS) - 6), reason, "", "", ""]]
    half = len(items) // 2
    return batch(worker, items[:half]) + batch(worker, items[half:])


def replay(worker, cases, ids, report, jobs, force_vulkan=False):
    """Preserve input indices across the original and strict Vulkan passes."""
    def run(group):
        inputs = [cases[i] for i in group]
        if force_vulkan:
            inputs = [(*entry[:-1], True) for entry in inputs]
        return zip(group, inputs, batch(worker, inputs), strict=True)

    counters = Counter()
    comparisons = Counter()
    eligible = []
    groups = (ids[i:i+256] for i in range(0, len(ids), 256))
    with ThreadPoolExecutor(jobs) as pool, gzip.open(report, "wt", encoding="utf-8") as output:
        count = 0
        for rows in pool.map(run, groups):
            for index, entry, row in rows:
                name, data, stage, version, es, kind, vulkan = entry
                item = dict(name=name, sha256=hashlib.sha256(data).hexdigest(), stage=stage,
                            version=version, es=es, kind=kind, vulkan=vulkan, id=index,
                            **dict(zip(COLUMNS, row, strict=True)))
                output.write(json.dumps(item, ensure_ascii=False) + "\n")
                counters[(item["reference"], item["frontend"])] += 1
                comparison = item["binary_comparison"]
                comparisons[comparison] += 1
                if comparison in {"identical", "header-only", "different", "local-missing"}:
                    eligible.append(index)
                count += 1
            if count % 5120 == 0:
                print(count, counters, flush=True)
    print(report, count, counters, comparisons, flush=True)
    if count != len(ids) or any(k[1] in {"worker-error", "compiler-error"} for k in counters):
        raise SystemExit("Missing cases or unexpected compiler or worker failures recorded")
    return eligible


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--worker", required=True, type=Path)
    parser.add_argument("--list", action="append", type=Path, default=[])
    parser.add_argument("--archive", action="append", type=Path, default=[])
    parser.add_argument("--manifest", action="append", type=Path, default=[])
    parser.add_argument("--report", required=True, type=Path)
    parser.add_argument("--vulkan-report", type=Path,
                        help="Recompile cases having valid reference binaries in Vulkan mode")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    skipped = Counter()
    paths = {Path(line) for file in args.list for line in file.read_text().splitlines() if line}
    cases = [entry for path in sorted(paths) for entry in sources(path, skipped)]
    for archive in args.archive:
        cases.extend(archive_cases(archive))
    for manifest in args.manifest:
        cases.extend(manifest_cases(manifest))
    if not cases:
        raise SystemExit("No shader cases")
    print(len(paths), "candidate files", dict(skipped), flush=True)
    print(len(cases), "inputs", Counter(c[5] for c in cases), flush=True)
    if args.vulkan_report and args.vulkan_report.resolve() == args.report.resolve():
        parser.error("The two reports must have distinct paths")
    worker = args.worker.resolve()
    eligible = replay(worker, cases, range(len(cases)), args.report, args.jobs)
    if args.vulkan_report:
        replay(worker, cases, eligible, args.vulkan_report, args.jobs, force_vulkan=True)


if __name__ == "__main__":
    main()
