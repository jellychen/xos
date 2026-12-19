"""Audit operator entry counts separately from numeric and geometric acceptance tests."""

import argparse
from collections import Counter, defaultdict
import csv
import json
import shutil
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parent
KERNEL = ROOT.parents[1] / "components" / "turbo-shape"
GROUPS = {"chamfer/e": "Chamfer::E", "chamfer/v": "Chamfer::V", "uv": "UVOps"}
RENAMED = {
    "Mirror_X": "MirrorX", "Mirror_Y": "MirrorY", "Mirror_Z": "MirrorZ",
    "CenterSplit_Slant": "CenterSplitSlant", "FillHole_Advanced": "FillHoleAdvanced",
    "ConvexHull_": "BuildConvexHull",
}


def declarations(root):
    """Read each public declaration with the path and line number of its name."""
    surface = root / "surface" / "operator"
    paths = sorted(surface.rglob("op.h")) + [root / "soup" / "modifier" / "op.h"]
    for path in paths:
        if path.parent.name == "modifier":
            group = "Soup"
        else:
            key = path.parent.relative_to(surface).as_posix()
            group = GROUPS.get(key, key.title() + "Ops")
        code = re.sub(r"/\*[\s\S]*?\*/|//[^\n]*", lambda m: "\n" * m[0].count("\n"),
                      path.read_text())
        facade = re.search(r"\bclass\s+(?:Soup)?OP\b[^;{]*\{", code)
        if not facade:
            raise ValueError(f"Cannot identify OP facade in {path}")
        body = code[facade.end():].split("};", 1)[0]
        for block in re.finditer(r"public:([\s\S]*?)(?=public:|private:|protected:|\Z)", body):
            public = re.sub(r"\{[^{}]*\}", lambda m: m[0] if m[0] == "{}" else
                            ";" + "\n" * m[0].count("\n"), block[1])
            for match in re.finditer(r"\b([A-Z]\w*)\s*\(", public):
                name = match[1]
                if name in ("OP", "SoupOP"):
                    continue
                # Inline bodies are shorter after masking. Only the newline counts are stable.
                offset = facade.end() + block.start(1)
                line = code.count("\n", 0, offset) + public.count("\n", 0, match.start()) + 1
                location = f"{path.relative_to(root)}:{line}"
                signature = " ".join(public[match.start():].split(";", 1)[0].split())
                yield (group, RENAMED.get(name, name)), signature, location


def inventory(root):
    """Count overloads in each public method family."""
    return Counter(key for key, _, _ in declarations(root))


def overload(key, signature):
    """Disambiguate overloads by arity, then by their distinguishing parameter types."""
    depth = 0
    count = 0
    for char in signature.split("(", 1)[1].strip():
        if char == ")" and not depth:
            break
        count = max(1, count)
        if char == "," and not depth:
            count += 1
        depth += int(char in "(<") - int(char in ")>")
    discriminator = {
        ("EdgeOps", "CenterSplit"): "Halfedge",
        ("EdgeOps", "Dissolve"): "Halfedge",
        ("EdgeOps", "CalcRingCutLineSegmentSequence"): "Halfedge",
        ("VertexOps", "ExpandAndShrink"): "Vertex",
        ("Soup", "Transform"): "function",
    }.get(key)
    params = signature.split("(", 1)[1]
    return (*key, count, bool(discriminator and re.search(rf"\b{discriminator}\b", params)))


def signatures(root):
    """Refuse ambiguous declaration matches, including new overloads of existing methods."""
    result = {}
    for key, signature, location in declarations(root):
        identity = overload(key, signature)
        if identity in result:
            raise ValueError(f"Ambiguous overload {location} and {result[identity]}")
        result[identity] = location, signature
    return result


def observed(path):
    """Count distinct executed signatures in llvm-profdata show --all-functions --counts."""
    pattern = r"^  (\S+):\n    Hash: .*\n    Counters: \d+\n    Function count: (\d+)"
    symbols = [(symbol, int(hits)) for symbol, hits in
               re.findall(pattern, path.read_text(), re.MULTILINE)
               if ("2OP" in symbol or "6SoupOP" in symbol) and int(hits)]
    if not symbols:
        raise ValueError("No operator counters in profile")
    demangled = subprocess.check_output(
        ["c++filt", "-n"], input="".join(name + "\n" for name, _ in symbols), text=True)
    counts = defaultdict(Counter)
    for signature, (_, hits) in zip(demangled.splitlines(), symbols, strict=True):
        match = re.match(r"XOS::TS::(?:Surface::([\w:]+)::OP|SoupOP)::(\w+)\(", signature)
        if match:
            counts[match[1] or "Soup", match[2]][signature] += hits
    return counts



def symbol_cases(directory):
    """Recover which test processes reached each symbol, including calls from helpers."""
    tool = shutil.which("llvm-profdata") or subprocess.check_output(
        ["xcrun", "--find", "llvm-profdata"], text=True).strip()
    cases = defaultdict(Counter)
    pattern = r"^  (\S+):\n    Hash: .*\n    Counters: \d+\n    Function count: (\d+)"
    for name in (directory / "profiles.txt").read_text().splitlines():
        raw = directory / name
        counts = subprocess.check_output([tool, "show", "--all-functions", "--counts", raw],
                                         text=True)
        for symbol, hits in re.findall(pattern, counts, re.MULTILINE):
            if ("2OP" in symbol or "6SoupOP" in symbol) and int(hits):
                cases[symbol][raw.stem] += int(hits)
    return cases


def csv_report(path, fields, rows):
    """Emit a portable UTF-8 report with reproducible row order."""
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(fields)
        writer.writerows(rows)


def line_gaps(directory):
    """Collect LLVM's own zero-count source lines without approximating region boundaries."""
    gaps = defaultdict(list)
    for line in (directory / "listing.txt").read_text().splitlines():
        if line.startswith("/") and line.endswith(":"):
            source = line[:-1]
        elif hit := re.match(r"^ *(\d+)\|\s*0\|", line):
            gaps[source].append(int(hit[1]))
    return gaps


def ranges(lines):
    """Compress consecutive missed lines for review."""
    result = []
    for line in sorted(set(lines)):
        if result and result[-1][1] + 1 == line:
            result[-1][1] += 1
        else:
            result.append([line, line])
    return " ".join(str(a) if a == b else f"{a}-{b}" for a, b in result)


def audit(directory, legacy, strict):
    """Join declarations with exact function records, case profiles and whole-file coverage."""
    old, new = signatures(legacy), signatures(KERNEL)
    if len(old) != 148 or not old.keys() <= new.keys():
        raise ValueError(f"Check legacy declaration inventory ({len(old)}): {old.keys()-new.keys()}")
    data = json.loads((directory / "coverage.json").read_text())["data"][0]
    cases = symbol_cases(directory)
    names = [f["name"] for f in data["functions"] if "2OP" in f["name"] or "6SoupOP" in f["name"]]
    demangled = subprocess.check_output(["c++filt", "-n"], input="\n".join(names) + "\n", text=True)
    readable = dict(zip(names, demangled.splitlines(), strict=True))
    records = {}
    for f in data["functions"]:
        signature = readable.get(f["name"], "")
        match = re.match(r"XOS::TS::(?:Surface::([\w:]+)::OP|SoupOP)::(\w+)\(", signature)
        if not match:
            continue
        key = overload((match[1] or "Soup", match[2]), signature)
        if key not in new:
            continue
        if key in records:
            raise ValueError(f"Ambiguous function match for {signature}")
        records[key] = f
    if missing := new.keys() - records.keys():
        raise ValueError(f"Missing compiled definitions: {missing}")
    gaps = line_gaps(directory)
    rows = []
    for key, (header, declaration) in sorted(new.items()):
        f = records[key]
        source = f["filenames"][0]
        regions = [r for r in f["regions"] if r[7] == 0 and r[5] == 0]
        branches = [count for b in f["branches"] for count in b[4:6]]
        first, last = min(r[0] for r in regions), max(r[2] for r in regions)
        tests = cases[f["name"]]
        if not tests or tests.total() != f["count"]:
            raise ValueError(f"Missing or inconsistent execution counters for {declaration}")
        rows.append([key[0], *old.get(key, ("", "")), header, declaration,
                     f"{Path(source).relative_to(KERNEL)}:{first}", f["count"],
                     sum(r[4] > 0 for r in regions), len(regions),
                     sum(c > 0 for c in branches), len(branches),
                     ranges(n for n in gaps[source] if first <= n <= last), " ".join(sorted(tests))])
    csv_report(directory / "operator-signatures.csv",
               ["group", "legacy_header", "legacy_entry", "header", "entry", "definition", "calls",
                "regions_hit", "regions", "branches_hit", "branches", "missed_lines", "tests"], rows)
    metrics = ("functions", "lines", "regions", "branches")
    files = []
    for file in sorted(data["files"], key=lambda item: item["filename"]):
        summary = file["summary"]
        source = file["filename"]
        files.append([str(Path(source).relative_to(KERNEL)),
                      *(summary[k][field] for k in metrics for field in ("covered", "count")),
                      ranges(gaps[source])])
    csv_report(directory / "operator-lines.csv",
               ["file", *(field for k in metrics for field in (k + "_hit", k)), "missed_lines"],
               files)
    print(f"Reached all {len(old)} original and {len(new) - len(old)} additional public overloads")
    incomplete = []
    for name in metrics:
        total = data["totals"][name]
        print(f"{name}: {total['covered']}/{total['count']} ({total['percent']:.2f}%)")
        if total["covered"] != total["count"]:
            incomplete.append(name)
    if strict and incomplete:
        raise SystemExit("Below 100%: " + ", ".join(incomplete))


def main():
    """Require the migrated method families and every associated overload to be reached."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("counts", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--legacy", type=Path, help="Optional original core/solid directory")
    parser.add_argument("--profiles", type=Path, help="Complete profile folder for per-case audit")
    parser.add_argument("--require-100", action="store_true", help="Require complete LLVM coverage")
    args = parser.parse_args()
    if args.require_100 and not args.profiles:
        parser.error("--require-100 needs --profiles")
    if args.profiles:
        if not args.legacy:
            parser.error("--profiles needs --legacy to verify declaration pairs")
        audit(args.profiles, args.legacy, args.require_100)
    if args.legacy:
        expected = inventory(args.legacy)
    else:
        with (ROOT / "operator-coverage.csv").open() as stream:
            expected = Counter({(row["group"], row["method"]): int(row["legacy_overloads"])
                                for row in csv.DictReader(stream)})
    if len(expected) != 112 or sum(expected.values()) != 148:
        raise ValueError("Check the original public operator inventory")
    actual = inventory(KERNEL)
    hits = observed(args.counts)
    rows = []
    for key, legacy_count in sorted(expected.items()):
        signatures = hits[key]
        if actual[key] < legacy_count or len(signatures) != actual[key]:
            raise ValueError(f"{key} has {legacy_count} legacy and {actual[key]} current "
                             f"declarations, {len(signatures)} executed signatures")
        rows.append([*key, legacy_count, actual[key], len(signatures), sum(signatures.values())])
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["group", "method", "legacy_overloads", "current_overloads",
                         "observed_signatures", "calls"])
        writer.writerows(rows)
    print(f"Reached {len(rows)} method families covering {sum(expected.values())} legacy entries")


if __name__ == "__main__":
    main()
