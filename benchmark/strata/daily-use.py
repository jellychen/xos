"""Generate independent manifests and replay typical desktop activity against a private volume."""

import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import random
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED


def generate(root, days, versions):
    """Derive every expected revision from source bytes without reading any Strata result."""
    project = Path(__file__).resolve().parents[2]
    assets = project / "benchmark/ui/samples/chat/assets"
    photos = [p.read_bytes() for p in sorted(assets.glob("*.jpg"))]
    source = project / "components/strata/fs"
    rng = random.Random(6417)
    state, history, commands = {}, {}, []
    unique = set()
    extras = versions - 1 - 5 * days if versions else 0
    if extras < 0:
        raise ValueError("Allow one initial version and five per day")
    if versions:
        commands.append(f"retain {versions}")
    notes = (project / "components/strata/README.md").read_text().splitlines()

    def record(data):
        """Deduplicate immutable test inputs outside the volume."""
        key = sha256(data).hexdigest()
        if not (root / key).exists():
            (root / key).write_bytes(data)
        return key

    def write(name, data, op="write"):
        """Record a complete file replacement."""
        state[name] = record(data)
        commands.append(f"{op} {name} {state[name]}")

    def move(old, new):
        """Apply an editor or download rename in the independent namespace."""
        state[new] = state.pop(old)
        commands.append(f"rename {old} {new}")

    def remove(name):
        """Delete an existing entry from the model."""
        del state[name]
        commands.append(f"delete {name}")

    def verify(label="live"):
        """Check an exact recursive namespace, including empty directories."""
        tree = state if label == "live" else history[label]
        manifest = "".join(f"{name} {tree[name]}\n" for name in sorted(tree))
        commands.append(f"verify {label} {record(manifest.encode())}")

    def commit(label, merged=False):
        """Record a durable view of the model and verify it immediately."""
        fingerprint = tuple(sorted(state.items()))
        if fingerprint in unique:
            raise RuntimeError(f"Repeated reference image {label}")
        unique.add(fingerprint)
        history[label] = state.copy()
        if not merged:
            commands.append(f"version {label}")
        verify(label)

    def package():
        """Create a reproducible real ZIP with the current source, notes and selected image."""
        output = BytesIO()
        with ZipFile(output, "w") as archive:
            for name, key in sorted(state.items()):
                if key != "-" and (name.startswith("/Source/") or name == "/Album/cover.jpg"):
                    archive.writestr(ZipInfo(name[1:]), (root / key).read_bytes(), ZIP_DEFLATED)
        return output.getvalue()

    for folder in ("/Source", "/Album", "/Downloads", "/Cache", "/Notes", "/Source/lib"):
        state[folder] = "-"
        commands.append(f"mkdir {folder}")
    for path in sorted(source.glob("*.cc")) + sorted(source.glob("*.h")):
        write("/Source/lib/" + path.name, path.read_bytes())
    write("/Album/cover.jpg", photos[-1])
    write("/Album/design.png", (project / "benchmark/ui/samples/design/dashboard/reference.png").read_bytes())
    write("/Source/README.md", b"Project\n\nNotes\n\nReview\n")
    write("/Notes/待办.md", "备份设计稿\n整理下载目录\n".encode())
    commit("start")
    for day in range(1, days + 1):
        morning, a, b, merged, evening = [f"{k}{day}" for k in ("morning", "edit", "design", "joined", "night")]
        note = f"# Workday {day}\n\n## Source\n\nDraft\n\n## Assets\n\nPending\n".encode()
        for edit in range(extras // days + (day <= extras % days)):
            draft = f"第 {day} 天，第 {edit + 1} 次保存\n" + "\n".join(notes[:1 + edit % len(notes)])
            write("/Notes/.draft", draft.encode())
            move("/Notes/.draft", "/Notes/待办.md")
            commit(f"draft-{day}-{edit}")
        write("/Source/.README.md.swp", note)
        move("/Source/.README.md.swp", "/Source/README.md")
        write("/Downloads/build.zip.part", package(), "download")
        move("/Downloads/build.zip.part", "/Downloads/build.zip")
        for i in range(16):
            write(f"/Cache/preview{i}", rng.randbytes(rng.randrange(8, 8192)))
        commit(morning)
        commands.extend([f"fork {a}", f"fork {b}", f"checkout {a}"])
        chosen = day % 3
        updated = note.replace(b"Draft", b"Approved")
        write("/Source/.temp", updated)
        move("/Source/.temp", "/Source/README.md")
        write("/Album/cover.jpg", photos[chosen])
        write(f"/Notes/review-{day}.txt", f"{day}: reviewed\n".encode())
        commit(a)
        commands.append(f"checkout {b}")
        state = history[morning].copy()
        verify()
        write("/Source/README.md", note.replace(b"Pending", b"Exported"))
        write("/Album/cover.jpg", photos[(chosen + 1) % 3])
        remove("/Cache/preview0")
        write("/Notes/待办.md", f"第 {day} 天，已归档\n".encode())
        commit(b)
        commands.append(f"merge {a} {b} {merged}")
        verify()
        state[f"/Album/{merged}.jpg"] = state["/Album/cover.jpg"]
        state["/Album/cover.jpg"] = history[a]["/Album/cover.jpg"]
        review = f"/Notes/review-{day}.txt"
        state[review] = history[a][review]
        state["/Source/README.md"] = record(updated.replace(b"Pending", b"Exported"))
        commit(merged, merged=True)
        commands.append(f"publish {a} {b}")
        verify()
        for i in range(1, 16):
            remove(f"/Cache/preview{i}")
        commands.append("rmdir /Cache")
        del state["/Cache"]
        commands.append("mkdir /Cache")
        state["/Cache"] = "-"
        commands.append("clear /Downloads/build.zip")
        state["/Downloads/build.zip"] = record(b"")
        verify()
        remove("/Downloads/build.zip")
        write("/Downloads/build.zip", package(), "download")
        remove("/Album/cover.jpg")
        write("/Album/cover.jpg", photos[-1])
        commit(evening)
        commands.extend(["gc", "reopen"])
        verify()
        for label in (rng.choice(list(history)), morning, a, b, merged, evening):
            commands.append(f"rollback {label}")
            state = history[label].copy()
            verify()
        commands.append("checkout main")
        verify()
    if versions and len(unique) != versions:
        raise RuntimeError("Wrong version count")
    commands.extend(["compact", "reopen"])
    for label in rng.sample(list(history), len(history)):
        verify(label)
        if versions:
            commands.append(f"rollback {label}")
            state = history[label].copy()
            verify()
    if versions:
        commands.extend(["checkout main", "reopen"])
        state = history[evening].copy()
    verify()
    (root / "commands").write_text("\n".join(commands) + "\n")


def main():
    """Run only in a temporary directory using public defaults and an unmodified 64-version budget."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--days", type=int, choices=range(1, 13), default=12)
    parser.add_argument("--versions", type=int, default=0,
                        help="Add editor autosaves to keep up to 2048 distinct versions")
    args = parser.parse_args()
    if not 0 <= args.versions <= 2048:
        parser.error("The archive test accepts up to 2048 versions")
    with tempfile.TemporaryDirectory() as root:
        generate(Path(root), args.days, args.versions)
        subprocess.run([args.executable.resolve(), root], check=True)


if __name__ == "__main__":
    main()
