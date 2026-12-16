"""Compare actual recursive deletion and same-name recreation, with and without a snapshot gap."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import os
from pathlib import Path
import runpy
import sys
import tempfile


BATCH = runpy.run_path(str(Path(__file__).with_name("compare-tree-batch.py")))
BASE = BATCH["GENERATOR"]["BASE"]
APPLY = BATCH["GENERATOR"]["APPLY"]
DROP = ("rm", "/docs", "--recursive")
RECREATE = [DROP, ("mkdir", "/docs")]


SUB = "/docs/sub"
REBUILD_SUB = [("rm", SUB, "--recursive"), ("mkdir", SUB)]


def nested_cases():
    """Rebind an inner directory while the peer edits the child, its parent or a sibling."""
    leaf = SUB + "/in"
    left = REBUILD_SUB + [("write", leaf, b"local")]
    empty = REBUILD_SUB
    add = [("write", SUB + "/add", b"other")]
    edit = [("write", leaf, b"peer")]
    sibling = [("write", "/docs/keep", b"changed")]
    replace = RECREATE + [("mkdir", SUB)]
    return {
        "inner-edit": (left, edit),
        "inner-delete": (left, [("rm", leaf)]),
        "inner-empty": (empty, edit),
        "inner-same": (REBUILD_SUB + [("write", leaf, b"in")], edit),
        "inner-empty-file": (REBUILD_SUB + [("write", leaf, b"")], edit),
        "inner-binary": (REBUILD_SUB + [("write", leaf, b"l\0")], [("write", leaf, b"r\0")]),
        "inner-add": (left, add),
        "inner-add-edit": (left, add + edit),
        "inner-sibling": (left, edit + sibling),
        "inner-parent-add": (left, edit + [("write", "/docs/other", b"more")]),
        "inner-prefix": (left, edit + [("mkdir", "/docs/sub2"), ("write", "/docs/sub2/in", b"v")]),
        "inner-move-child": (left, [("mv", leaf, "/moved")]),
        "inner-move": (left, [("mv", SUB, "/moved")]),
        "inner-both": (left, REBUILD_SUB + edit),
        "inner-both-empty": (empty, REBUILD_SUB),
        "inner-both-add": (REBUILD_SUB + add, REBUILD_SUB + [("write", SUB + "/b", b"b")]),
        "inner-peer-delete": (left, [REBUILD_SUB[0]]),
        "inner-peer-file": (left, [REBUILD_SUB[0], ("write", SUB, b"file")]),
        "inner-outer-both": (left, replace + edit),
        "inner-outer-drop": (left, [DROP]),
        "inner-outer-empty": (left, RECREATE),
        "inner-outer-add": (left, RECREATE + [("write", "/docs/new", b"x")]),
        "inner-outer-move": (left, [("mv", "/docs", "/moved")]),
        "inner-outer-edit": (replace + [("write", leaf, b"local")], edit + sibling),
    }


def identical_cases():
    """Rebuild the complete original subtree, leaving only directory identity changed."""
    identical = RECREATE + [
        ("mkdir", path) if value is None else ("write", path, value)
        for path, value in BASE.items() if path.startswith("/docs/")
    ]
    leaf = SUB + "/in"
    return {
        "exact-edit": (identical, [("write", "/docs/draft", b"a\nb\nC\n")]),
        "exact-binary": (identical, [("write", "/docs/keep", b"\x00\x7f\x01")]),
        "exact-delete": (identical, [("rm", "/docs/keep")]),
        "exact-empty": (identical, [("write", "/docs/keep", b"")]),
        "exact-add": (identical, [("write", "/docs/new", b"peer")]),
        "exact-subdir": (identical, [("mkdir", "/docs/empty")]),
        "exact-inner-edit": (identical, [("write", leaf, b"peer")]),
        "exact-inner-move": (identical, [("mv", SUB, "/elsewhere")]),
        "exact-move": (identical, [("mv", "/docs", "/elsewhere")]),
        "exact-drop": (identical, [DROP]),
        "exact-both": (identical, identical),
        "exact-inner-both": (identical, REBUILD_SUB + [("write", leaf, BASE[leaf])]),
    }


def mixed_cases():
    """Combine listing edits with edits to surviving names and descendants."""
    leaf = SUB + "/in"
    draft = "/docs/draft"
    rebuilt = RECREATE + [("write", draft, b"A\nb\nc\n"), ("mkdir", SUB),
                          ("write", leaf, b"replaced")]
    edit = [("write", draft, b"a\nb\nC\n")]
    modify = [("write", leaf, b"peer")]
    insert = [("write", SUB + "/extra", b"more")]
    rename = [("mv", "/docs/keep", "/docs/saved")]
    add = [("write", "/docs/report", b"new")]
    return {
        "mix-two-edits": (rebuilt, edit + modify),
        "mix-rename-edit": (rebuilt, rename + edit),
        "mix-rename-inner": (rebuilt, rename + modify),
        "mix-rename-add": (rebuilt, rename + insert),
        "mix-add-inner": (rebuilt, add + modify),
        "mix-add-two": (rebuilt, add + insert),
        "mix-edit-insert": (rebuilt, edit + insert),
        "mix-move-edit": (rebuilt, [("mv", leaf, "/out")] + edit),
        "mix-move-parent": (rebuilt, [("mv", SUB, "/out")] + edit),
        "mix-inner-rename": (rebuilt, [("mv", leaf, SUB + "/renamed")]),
        "mix-edit-drop": (rebuilt, edit + [REBUILD_SUB[0]]),
        "mix-both": (rebuilt, RECREATE + edit + [("mkdir", SUB)] + modify),
        "mix-inner-delete": (rebuilt, [("rm", leaf)]),
        "mix-inner-file": (rebuilt, [("rm", leaf), ("write", leaf, b"peer")]),
        "mix-inner-folder": (rebuilt, [("rm", leaf), ("mkdir", leaf)]),
        "mix-inner-deeper": (rebuilt, [("rm", leaf), ("mkdir", leaf),
                                       ("write", leaf + "/note", b"added")]),
        "mix-edited-move": (rebuilt, modify + [("mv", leaf, "/out")]),
        "mix-listed-move": (rebuilt, add + [("mv", leaf, "/out")]),
        "mix-inner-sibling": (rebuilt, [("mv", leaf, "/docs/renamed")]),
        "mix-inner-copy": (rebuilt, [("mv", leaf, "/out"), ("write", leaf, b"again")]),
        "mix-listed-edit-move": (rebuilt, add + modify + [("mv", leaf, "/out")]),
        "mix-edited-rename": (rebuilt, modify + [("mv", leaf, SUB + "/renamed")]),
        "mix-edited-shallow": (rebuilt, edit + [("mv", draft, "/out")]),
        "mix-edited-gone": (RECREATE, modify + [("mv", leaf, "/out")]),
        "mix-move-modified": (rebuilt, [("mv", leaf, "/out"), ("write", "/out", b"peer")]),
        "mix-move-match": (rebuilt, [("write", leaf, b"replaced"), ("mv", leaf, "/out")]),
        "mix-move-gone": (RECREATE + [("mkdir", SUB)], modify + [("mv", leaf, "/out")]),
        "mix-move-empty": (RECREATE, [("write", leaf, b""), ("mv", leaf, "/out")]),
        "mix-move-original": (RECREATE, [("write", leaf, BASE[leaf]), ("mv", leaf, "/out")]),
        "mix-move-delete": ([("rm", leaf)], modify + [("mv", leaf, "/out")]),
        "mix-move-file": ([("rm", leaf), ("write", leaf, b"fresh")],
                          modify + [("mv", leaf, "/out")]),
        "mix-move-file-unchanged": ([("rm", leaf), ("write", leaf, BASE[leaf])],
                                    modify + [("mv", leaf, "/out")]),
    }


def cases(nested=False, identical=False, mixed=False):
    """Use a real delete, not a rename. Exercise both directions for every fixture."""
    new = RECREATE + [("write", "/docs/new", b"new")]
    add = [("write", "/docs/more", b"more")]
    edit = [("write", "/docs/draft", b"a\nb\nC\n")]
    draft = RECREATE + [("write", "/docs/draft", b"A\nb\nc\n")]
    scenarios = {
        "add": (new, add),
        "edit": (new, edit),
        "remove": (new, [("rm", "/docs/keep")]),
        "empty": (RECREATE, add),
        "collide": (new, [("write", "/docs/new", b"peer")]),
        "same-bytes": (new, [("write", "/docs/new", b"new")]),
        "reused-leaf": (draft, edit),
        "same-original": (RECREATE + [("write", "/docs/draft", BASE["/docs/draft"])], edit),
        "rename-child": (new, [("mv", "/docs/keep", "/kept")]),
        "rename-folder": (new, [("mv", "/docs", "/elsewhere")]),
        "nested-add": (new, [("write", "/docs/sub/extra", b"extra")]),
        "nested-rebuild": (new + [("mkdir", "/docs/sub"), ("write", "/docs/sub/new", b"fresh")],
                           [("write", "/docs/sub/in", b"edited")]),
        "both": (new, RECREATE + add),
        "both-conflict": (new, RECREATE + [("write", "/docs/new", b"peer")]),
        "peer-delete": (new, [DROP]),
        "peer-file": (new, [DROP, ("write", "/docs", b"file")]),
        "reused-binary": (RECREATE + [("write", "/docs/draft", b"X\0")],
                          [("write", "/docs/draft", b"Y\0")]),
        "reused-overlap": (draft, [("write", "/docs/draft", b"Z\nb\nc\n")]),
        "reused-deleted": (draft, [("rm", "/docs/draft")]),
        "reused-empty": (RECREATE + [("write", "/docs/draft", b"")], edit),
        "nested-same-name": (RECREATE + [("mkdir", "/docs/sub"), ("write", "/docs/sub/in", b"old")],
                             [("write", "/docs/sub/in", b"remote")]),
        "recreate-twice": (new + RECREATE + [("write", "/docs/draft", b"A\nb\nc\n")], edit),
        "unicode-empty": (new + [("write", "/docs/图像.bin", b"")],
                          [("write", "/docs/说明.md", "一行\n".encode())]),
        "both-empty": (RECREATE, RECREATE),
        "replace-vs-drop": (draft, [DROP]),
        "replace-vs-move": (draft, [("mv", "/docs", "/elsewhere")]),
        "nested-and-direct": (new, add + [("write", "/docs/sub/extra", b"extra")]),
        "nested-empty": (RECREATE, [("write", "/docs/sub/extra", b"extra")]),
        "nested-both-add": (new + [("mkdir", "/docs/sub"), ("write", "/docs/sub/local", b"1")],
                            [("write", "/docs/sub/extra", b"extra")]),
        "sibling-prefix": (draft + [("mkdir", "/docs2"), ("write", "/docs2/f", b"first")],
                           edit + [("mkdir", "/docs2"), ("write", "/docs2/g", b"second")]),
        "replace-and-add": (draft, edit + add),
        "replace-and-remove": (draft, edit + [("rm", "/docs/keep")]),
        "file-only": ([("rm", "/docs/draft"), ("write", "/docs/draft", b"A\nb\nc\n")], edit),
        "file-only-overlap": ([("rm", "/docs/draft"), ("write", "/docs/draft", b"other")], edit),
        "empty-child": (new + [("mkdir", "/docs/empty")], add),
        "new-folder": (new, [("mkdir", "/docs/fresh"), ("write", "/docs/fresh/in", b"extra")]),
        "same-rebuilt-leaf": (draft, RECREATE + edit),
        "replace-kind": (RECREATE + [("mkdir", "/docs/draft")], edit),
        "double-nested": (new, [("mkdir", "/docs/sub/b"), ("write", "/docs/sub/b/x", b"v")]),
        "new-sibling": (new, [("write", "/root-file", b"peer")]),
    }
    if nested:
        scenarios = nested_cases()
    if identical:
        scenarios = identical_cases()
    if mixed:
        scenarios = mixed_cases()
    for label, pair in scenarios.items():
        for split in (False, True):
            for reverse in (False, True):
                name = "-".join((label, "split" if split else "one", "source" if reverse else "target"))
                yield name, split, pair[::-1] if reverse else pair


def run_case(args, sdk, case):
    """Check the intermediate missing directory as well as the final trees and rollback."""
    label, split, pair = case
    program = []
    APPLY({}, [("mkdir", p) if v is None else ("write", p, v) for p, v in BASE.items()], program)
    model = {"base": BASE}
    operations = {}
    checkpoints = []
    for side, edits in zip(("left", "right"), pair):
        model[side] = BASE.copy()
        operations[side] = edits
        if split and edits[:2] in (RECREATE, REBUILD_SUB):
            checkpoints.append(side)
            APPLY(model[side], edits[:1], program)
            program[-1] = "checkpoint"
            model["removed-" + side] = model[side].copy()
            edits = edits[1:]
        APPLY(model[side], edits, program)
    if args.replay:
        record = args.replay[label]
        if record["commands"] != program:
            raise ValueError(f"Changed input for {label}")
        failure = record["conflict"]
        images = {name: {p: bytes.fromhex(v) if v is not None else None for p, v in tree.items()}
                  for name, tree in record["views"].items()}
    else:
        with tempfile.TemporaryDirectory() as folder:
            _, failure, images = BATCH["upstream"](Path(folder), args.layerfs, sdk, BASE,
                                                   operations, checkpoints, record_errors=True)
    if set(images) != set(model) | {"merged"} or (failure and images["merged"] != images["left"]):
        raise ValueError(f"Incomplete history or changed refused destination for {label}")
    directory = args.output / (label + ".json")
    data = {name: {p: v.hex() if v is not None else None for p, v in tree.items()}
            for name, tree in images.items()}
    directory.write_text(json.dumps({"views": data, "conflict": failure, "commands": program},
                                    sort_keys=True, indent=2) + "\n")
    for shared in (False, True):
        row = BATCH["validate"](args.strata, program, model, failure, images, label, shared)
        outcome = row[-1]
        if failure.get("error") == "Failed":
            outcome = "upstream-error" if outcome == "pass" else "upstream-error|" + outcome
        yield (label, "workspace" if shared else "standalone", len(checkpoints),
               *row[:7], outcome)


def execute(args, sdk):
    """Preserve exported fixtures on mismatch and permit resuming new stores by ordinal."""
    failures = []
    refused = []
    selected = list(cases(args.nested, args.identical, args.mixed))[args.start:args.stop]
    if not selected:
        raise ValueError("No selected cases")
    args.output.mkdir()
    with (args.output / "results.csv").open("x") as stream, ThreadPoolExecutor(args.jobs) as pool:
        rows = csv.writer(stream, lineterminator="\n")
        rows.writerow(("case", "layout", "checkpoints", "bytes", "lf_count", "count",
                       "lf_conflicts", "conflicts", "lf_sha256", "sha256", "result"))
        for group in pool.map(lambda case: list(run_case(args, sdk, case)), selected):
            rows.writerows(group)
            stream.flush()
            for row in group:
                if row[-1] == "upstream-error":
                    refused.append(row[:2])
                elif row[-1] != "pass":
                    failures.append(row[:2])
    print(f"{len(selected) * 2} comparisons, {len(failures)} different, "
          f"{len(refused)} upstream errors with unchanged destination")
    if failures:
        raise SystemExit(f"Different results in {failures}")
    if refused:
        # Distinguish missing upstream decisions from an actual replay mismatch.
        print("Incomplete decision comparison due to LayerFS errors", file=sys.stderr)
        raise SystemExit(3)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path)
    parser.add_argument("layerfs", type=Path, nargs="?")
    parser.add_argument("sdk", type=Path, nargs="?")
    parser.add_argument("output", type=Path)
    parser.add_argument("--replay", type=Path, help="A prior export with all input and output trees")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--individual", action="store_true",
                        help="Apply each Strata edit separately at the same snapshot boundaries")
    corpus = parser.add_mutually_exclusive_group()
    corpus.add_argument("--nested", action="store_true", help="Test inner directory replacements")
    corpus.add_argument("--identical", action="store_true",
                        help="Restore all original paths and bytes after recursive deletion")
    corpus.add_argument("--mixed", action="store_true",
                        help="Combine concurrent moves, listing changes and file edits")
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--stop", type=int)
    args = parser.parse_args()
    if args.start < 0 or args.jobs < 1:
        parser.error("Invalid start or job count")
    args.strata = args.strata.resolve(strict=True)
    if args.individual:
        os.environ.pop("STRATA_TREE_BATCH", None)
    else:
        os.environ["STRATA_TREE_BATCH"] = "1"
    if args.replay:
        if args.sdk or args.layerfs:
            parser.error("Pass only the Strata executable and output with --replay")
        args.replay = json.loads(args.replay.read_text())
        if set(args.replay) != {label for label, _, _ in cases(args.nested, args.identical, args.mixed)}:
            raise ValueError("Incomplete or stale recreation corpus")
        execute(args, None)
    else:
        if not args.layerfs or not args.sdk:
            parser.error("Provide the LayerFS CLI and SDK executable or source checkout")
        args.layerfs = args.layerfs.resolve(strict=True)
        BATCH["with_probe"](args.sdk.resolve(strict=True), lambda sdk: execute(args, sdk))
