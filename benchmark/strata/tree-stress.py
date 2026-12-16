"""Combine independently exported LayerFS subtrees and verify all eight Strata views."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import os
from pathlib import Path
import random
import runpy
import subprocess


SOURCE = runpy.run_path(str(Path(__file__).with_name("compare-tree.py")))
BASE = SOURCE["BASE"]
APPLY = SOURCE["apply"]
DIGEST = SOURCE["digest"]


def source_cases(path):
    """Reject stale or incomplete oracle exports before generating a replay."""
    fixtures = json.loads(path.read_text())
    cases = {}
    for name, pair in SOURCE["cases"]():
        result = fixtures.pop(name)
        program = []
        APPLY({}, [("mkdir", p) if v is None else ("write", p, v) for p, v in BASE.items()],
              program)
        for branch, edits in zip(("left", "right"), pair):
            APPLY(BASE.copy(), edits + [("write", "/" + branch, branch.encode())], program)
        if result["program"] != DIGEST({"/": "\n".join(program).encode()}):
            raise ValueError(f"Changed source case {name}")
        tree = {p: None if v is None else bytes.fromhex(v) for p, v in result["tree"].items()
                if p not in ("/left", "/right")}
        cases[name] = (pair, result["conflicts"], tree)
    if fixtures:
        raise ValueError("Unknown reference cases")
    return cases


def rename(prefix, change):
    """Translate only names. Payloads and recursive deletion flags remain literal."""
    op, path, *args = change
    if op == "mv":
        args[0] = prefix + args[0]
    return op, prefix + path, *args


def scenario(cases, width, seed, mode):
    """Build independent edits under sibling names with shared prefixes and randomized order."""
    rng = random.Random(seed)
    clean = [name for name, (_, paths, _) in cases.items() if not paths]
    refused = [name for name in cases if name not in clean]
    groups = [rng.choice(clean) for _ in range(width)]
    if mode == "one":
        groups[rng.randrange(width)] = rng.choice(refused)
    elif mode == "many":
        groups = [rng.choice(refused) for _ in groups]
    names = ["/g" + str(i) for i in range(width)]
    rng.shuffle(names)
    base, output, conflicts = {}, {}, []
    sides = [[], []]
    for index, (prefix, case) in enumerate(zip(names, groups)):
        pair, errors, tree = cases[case]
        base[prefix] = output[prefix] = None
        base.update((prefix + p, v) for p, v in BASE.items())
        output.update((prefix + p, v) for p, v in tree.items())
        conflicts.extend(prefix + p for p in errors)
        for arm, changes in enumerate(pair):
            sides[arm].append([rename(prefix, edit) for edit in changes])
        # This extra file never moves. Vary boundary sizes to catch misdirected
        # block references and detect unexpected coupling across sibling groups.
        size = rng.choice([0, 1, 127, 4095, 4096, 4097, 65535, 65536, 65537]) if not index else 35
        base[prefix + "/other"] = output[prefix + "/other"] = rng.randbytes(size)
    commands = []
    APPLY({}, [("mkdir", p) if v is None else ("write", p, v) for p, v in base.items()], commands)
    expected = {"base": base, "rollback": base}
    operations = {}
    for branch, edits in zip(("left", "right"), sides):
        rng.shuffle(edits)
        state = base.copy()
        operations[branch] = [item for group in edits for item in group]
        APPLY(state, operations[branch], commands)
        expected[branch] = state
    expected["active"] = expected["right"]
    for key in ("merged", "checkout", "restored"):
        expected[key] = expected["left"] if conflicts else output
    return commands, expected, conflicts, groups, operations


def verify_reference(row, trial, seed, mode, shared, expected, conflicts, groups, operations):
    """Require a generated tree to match the prior direct LayerFS run, including both heads."""
    values = {
        "trial": trial, "seed": seed, "mode": mode,
        "layout": "workspace" if shared else "standalone",
        "groups": len(groups), "edits": sum(map(len, operations.values())),
        "lf_count": len(conflicts), "lf_conflicts": "|".join(sorted(conflicts)),
        "lf_sha256": DIGEST(expected["merged"]),
    }
    for label in ("base", "left", "right"):
        values[f"lf_{label}_sha256"] = DIGEST(expected[label])
    for field, value in values.items():
        if row[field] != str(value):
            raise ValueError(f"Different LayerFS reference at trial {trial} for {field}")


def replay(binary, corpus, width, trial, reference=None):
    """Require exact bytes, no unexpected names, the full count and a bounded path report."""
    number, seed = trial
    mode = ("clean", "one", "clean", "many")[number % 4]
    commands, expected, conflicts, groups, operations = scenario(corpus, width, seed, mode)
    env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
    env.pop("STRATA_TEST_LEGACY", None)
    env.pop("STRATA_TEST_WORKSPACES", None)
    shared = (number // 4) % 2 == 1
    if reference is not None:
        verify_reference(reference, number, seed, mode, shared, expected, conflicts, groups, operations)
    if shared:
        env["STRATA_TEST_WORKSPACES"] = "1"
    proc = subprocess.run([binary], env=env, text=True, input="\n".join(commands) + "\n",
                          capture_output=True, check=False, timeout=180)
    if proc.returncode:
        raise RuntimeError((number, seed, mode, proc.stderr, groups))
    lines = proc.stdout.splitlines()
    status, count, *paths = lines[0].split("\t")
    issues = []
    if status != ("conflict" if conflicts else "clean") or int(count) != len(conflicts):
        issues.append(f"decision-{status}-{count}")
    if len(paths) != min(len(conflicts), 20) or len(set(paths)) != len(paths) or not set(paths) <= set(conflicts):
        issues.append("paths")
    # Remove only from fresh dictionaries. Some expected views deliberately
    # share the same immutable expected image.
    remaining = {view: image.copy() for view, image in expected.items()}
    missing = object()
    checked = 0
    for line in lines[1:]:
        view, path, value = line.split("\t")
        data = None if value == "dir" else bytes.fromhex(value)
        if remaining[view].pop(path, missing) != data and len(issues) < 5:
            issues.append(f"{view}-{path}")
        checked += len(data or b"")
    for view, absent in remaining.items():
        if absent and len(issues) < 5:
            issues.append(f"{view}-missing-{next(iter(absent))}")
    return (number, seed, "workspace" if shared else "standalone", mode, len(groups),
            len(commands) - 3, len(lines) - 1, checked, len(conflicts), int(count),
            "|".join(issues) or "pass")


def main():
    """Keep a deterministic replay address for every failed trial, even under parallel execution."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("oracle", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seed", type=int, default=612160)
    parser.add_argument("--rounds", type=int, default=512)
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--width", type=int, default=32)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--reference", type=Path,
                        help="Also check the four trees and all conflict paths against compare-tree-batch CSV")
    args = parser.parse_args()
    if min(args.rounds, args.width, args.jobs) < 1 or args.start < 0:
        parser.error("Use positive rounds, width and jobs, and a nonnegative start")
    cases = source_cases(args.oracle)
    trials = [(i, args.seed + i) for i in range(args.start, args.start + args.rounds)]
    references = {}
    if args.reference:
        with args.reference.open(newline="") as stream:
            for row in csv.DictReader(stream):
                number = int(row["trial"])
                if number in references:
                    raise ValueError(f"Duplicate reference for trial {number}")
                references[number] = row
        if any(number not in references for number, _ in trials):
            raise ValueError("Missing direct LayerFS reference")

    def check(trial):
        return replay(args.binary.resolve(), cases, args.width, trial, references.get(trial[0]))

    failures = []
    with args.output.open("x", newline="") as report, ThreadPoolExecutor(args.jobs) as pool:
        rows = csv.writer(report, lineterminator="\n")
        rows.writerow(("trial", "seed", "layout", "mode", "groups", "edits", "entries", "bytes",
                       "expected_conflicts", "observed_conflicts", "result"))
        for row in pool.map(check, trials):
            rows.writerow(row)
            report.flush()
            if row[-1] != "pass":
                failures.append(row[0])
    if failures:
        raise SystemExit(f"{len(failures)} differing trials, first ten {failures[:10]}")


if __name__ == "__main__":
    main()
