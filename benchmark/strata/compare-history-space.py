"""Compare complete closed stores retaining an identical sequence of real project revisions."""

import argparse
import csv
from hashlib import sha256
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
ALLOCATION = runpy.run_path(str(HERE / "compare-space.py"))["allocation"]


def sample(root, strata, layer, count):
    """Replace real source files and photographs, then verify every retained path on both sides."""
    project = HERE.parents[1]
    assets = project / "benchmark/ui/samples/chat/assets"
    photos = [path.read_bytes() for path in sorted(assets.glob("*.jpg"))]
    if len(set(photos)) < 2:
        raise ValueError("at least two distinct photographs required")
    original = (project / "components/strata/fs/database/sqlite/sqlite3.c").read_bytes()
    notes = (project / "components/strata/README.md").read_bytes()
    tree = {"code.c": original, "photo.jpg": photos[0], "notes.md": notes}
    initial, fixtures = root / "initial", root / "fixtures"
    initial.mkdir()
    fixtures.mkdir()
    env = {**os.environ, "LAYERFS_ROOT": str(root / "layer"), "LAYERFS_CALLER": "strata-test",
           "STRATA_TEST_BACKEND": "default"}
    env.pop("LAYERFS_HOME", None)
    env.pop("STRATA_TEST_LEGACY", None)
    env.pop("STRATA_TEST_COMPRESSION", None)

    def call(*args, data=None):
        """Keep each upstream operation in a separate process and a private home."""
        proc = subprocess.run([layer, *args, "--json"], cwd=root, env=env,
                              input=data, capture_output=True)
        if proc.returncode:
            raise RuntimeError((args, proc.stdout, proc.stderr))
        return json.loads(proc.stdout)

    def record(data):
        """Keep the independent reference bytes outside both measured stores."""
        fingerprint = sha256(data).hexdigest()
        path = fixtures / fingerprint
        if not path.exists():
            path.write_bytes(data)
        return fingerprint

    commands = []
    for name, data in tree.items():
        (initial / name).write_bytes(data)
        commands.append(f"write /{name} {record(data)}")
    commands.extend(["version v0", "fork draft", "checkout draft"])
    call("store", "create", "s")
    call("project", "init", "s/p", initial)
    call("branch", "fork", "s/p", "draft")
    commits = [call("branch", "get", "s/p", "draft")["commit"]]
    images = [tree.copy()]
    for revision in range(1, count):
        if revision % 3 == 1:
            name = "code.c"
            offset = original.index(b"\n", revision * 17167) + 1
            data = original[:offset] + f"/* Revision {revision} */\n".encode() + original[offset:]
        elif revision % 3 == 2:
            name, data = "photo.jpg", photos[(revision // 3 + 1) % len(photos)]
        else:
            name, data = "notes.md", notes + f"\nReview {revision}\n".encode()
        if data == tree[name]:
            raise ValueError("a revision had no change")
        tree[name] = data
        images.append(tree.copy())
        commands.extend([f"write /{name} {record(data)}", f"version v{revision}"])
        result = call("file", "write", "s/p", "draft", "/" + name, data=data)
        commits.append(result["commit"])
    if len(set(commits)) != count:
        raise ValueError("missing independent commits")
    commands.append("reopen")
    total = 0
    for index, (image, commit) in enumerate(zip(images, commits)):
        manifest = "".join(f"/{name} {record(image[name])}\n" for name in sorted(image))
        commands.append(f"verify v{index} {record(manifest.encode())}")
        with tempfile.TemporaryDirectory(dir=root) as temp:
            out = Path(temp) / "export"
            call("project", "export", "s/p", out, "--branch", "draft", "--at", commit)
            actual = {path.name: path.read_bytes() for path in out.iterdir()}
            if actual != image:
                raise RuntimeError(f"LayerFS export differs at revision {index}")
        total += sum(map(len, image.values()))
    (fixtures / "commands").write_text("\n".join(commands) + "\n")
    store = root / "strata"
    output = subprocess.check_output([strata, fixtures, store], cwd=root, env=env, text=True)
    row, = csv.DictReader(output.splitlines())
    if int(row["verified_bytes"]) != total or int(row["versions"]) != count:
        raise ValueError(row)
    return count, len(tree), total, ALLOCATION(store), ALLOCATION(root / "layer"), "pass"


def main():
    """Write only results of runs whose complete histories have been checked."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("--versions", type=int, default=32, choices=range(2, 65))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="strata-history-comparison-") as folder:
        result = sample(Path(folder), args.strata.resolve(strict=True),
                        args.layerfs.resolve(strict=True), args.versions)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("versions", "files", "verified_bytes", "strata_disk", "layerfs_disk", "verified"))
    writer.writerow(result)
    if result[3] >= result[4]:
        raise SystemExit("Strata history is not smaller")


if __name__ == "__main__":
    main()
