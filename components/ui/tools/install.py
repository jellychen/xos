"""Build a staged desktop UI SDK from the repository's current Xmake configuration."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import platform
import shutil
import subprocess
import sys

UI = Path(__file__).resolve().parents[1]
ROOT = UI.parents[1]
SAMPLES = ROOT / "benchmark/ui/samples"


def fingerprints(root):
    return {p.relative_to(root).as_posix(): sha256(p.read_bytes()).hexdigest()
            for p in sorted(root.rglob("*")) if p.is_file()}


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path, help="New or empty SDK directory")
    parser.add_argument("--compare-with", type=Path, help="Earlier installed SDK to check for header drift")
    parser.add_argument("--verify", action="store_true", help="Build the installed CMake sample")
    parser.add_argument("--skia-root", type=Path)
    parser.add_argument("--skia-libdir", type=Path)
    parser.add_argument("--abseil-root", type=Path)
    parser.add_argument("--abseil-source", type=Path, help="Matching source tree if the Abseil SDK omits LICENSE")
    parser.add_argument("--expat-root", type=Path, help="Matching Expat source tree with COPYING")
    parser.add_argument("--expat-prefix", type=Path, help="Installed Expat prefix for the CMake consumer")
    args = parser.parse_args()
    dest = args.prefix.resolve()
    if dest.exists() and (not dest.is_dir() or any(dest.iterdir())):
        parser.error("Choose an empty staging directory to avoid mixing SDK versions")
    if args.verify and not args.skia_root:
        parser.error("--verify requires --skia-root")
    for target in ("ui", "ui_quick_start", "ui_update_tests"):
        run("xmake", "build", target)
    run("xmake", "run", "ui_update_tests")
    dest.mkdir(parents=True, exist_ok=True)
    for package in ("common", "flexbox-layouter", "ui"):
        run("xmake", "install", "-o", str(dest), package)
    config = dest / "lib/cmake/XOSUI/XOSUIConfig.cmake"
    if "clipboard" in config.read_text(encoding="utf-8"):
        run("xmake", "install", "-o", str(dest), "clipboard")
    share = dest / "share/nxr-ui"
    sample = share / "examples"
    shutil.copytree(SAMPLES / "quick-start", sample / "quick-start")
    shutil.copy2(SAMPLES / "sample-assets.h", sample)
    shutil.copy2(UI / "tools" / "figma-import.py", share)
    headers = fingerprints(dest / "include/ui")
    previous = fingerprints(args.compare_with / "include/ui") if args.compare_with else {}
    if args.compare_with and "ui.h" not in previous:
        parser.error("Comparison SDK has no include/ui/ui.h")
    drift = {key: sorted(group) for key, group in (
        ("removed", previous.keys() - headers.keys()),
        ("added", headers.keys() - previous.keys()),
        ("modified", {key for key in headers.keys() & previous.keys() if headers[key] != previous[key]}),
    )} if args.compare_with else None
    for name, root, candidates in (
        ("skia", args.skia_root, ("LICENSE",)),
        ("abseil", args.abseil_source or args.abseil_root, ("LICENSE", "NOTICE", "share/absl/LICENSE")),
        ("expat", args.expat_root, ("COPYING", "expat/COPYING")),
    ):
        if not root:
            continue
        for file in candidates:
            src = root / file
            if src.is_file():
                target = share / "licenses" / name / src.name
                target.parent.mkdir(exist_ok=True, parents=True)
                if not target.exists():
                    shutil.copy2(src, target)
    # Record evidence only. A matching filename does not establish redistribution rights.
    notices = {name: digest for name, digest in fingerprints(dest / "share").items()
               if "/licenses/" in name.lower()}
    for lib in ("flexbox-layouter/licenses/yoga/", "common/licenses/fmt/", "common/licenses/nlohmann-json/"):
        if not any(name.startswith(lib) for name in notices):
            raise ValueError(f"Missing bundled notice under {lib}")
    review = ["Skia and linked codecs", "Abseil", "Expat", "fonts and sample assets",
              "optional platform libraries, WebView, video, graphics runtimes", "product licensing"]
    external = {name: any(f"/licenses/{name}/" in key for key in notices)
                for name in ("skia", "abseil", "expat")}
    manifest = {"sdk_format": 1, "external_notices_present": external, "system": platform.system(), "machine": platform.machine(),
                "release_status": "candidate", "headers": headers, "changes": drift,
                "libraries": fingerprints(dest / "lib"), "runtime": fingerprints(dest / "bin"),
                "notices": notices, "review_required": review}
    removed_api = False
    if args.verify:
        from tempfile import TemporaryDirectory
        with TemporaryDirectory(prefix="ui-sdk-") as build:
            prefixes = [dest.as_posix()]
            if args.abseil_root:
                prefixes.append(args.abseil_root.resolve().as_posix())
            if args.expat_prefix:
                prefixes.append(args.expat_prefix.resolve().as_posix())
            flags = ["-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_PREFIX_PATH=" + ";".join(prefixes),
                     "-DXOS_SKIA_ROOT=" + args.skia_root.resolve().as_posix()]
            if args.skia_libdir:
                flags.append("-DXOS_SKIA_LIBDIR=" + args.skia_libdir.resolve().as_posix())
            # Fail on dependency leaks from disabled components and incomplete header installs.
            inventory = Path(build) / "all-headers.cc"
            inventory.write_text("".join(f"#include <ui/{name}>\n" for name in headers if name.endswith(".h")),
                                 encoding="utf-8")
            flags.append("-DXOS_UI_CHECK_HEADERS=" + inventory.as_posix())
            run("cmake", "-S", str(sample / "quick-start"), "-B", build, *flags)
            run("cmake", "--build", build, "--config", "Release")
            run("ctest", "--test-dir", build, "-C", "Release", "--output-on-failure")
            from api_inventory import check_declarations
            prior = args.compare_with / "share/nxr-ui" if args.compare_with else None
            counts = check_declarations(build, share, prior)
            manifest["api_counts"] = counts
            if counts is not None:
                print(f"Indexed {sum(counts.values())} public declarations")
            changes = share / "api-changes.json"
            if changes.is_file():
                removed_api = bool(json.loads(changes.read_text(encoding="utf-8"))["removed"])
    (share / "sdk.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Staged {len(headers)} UI headers, {len(notices)} bundled notices at {dest}")
    if removed_api or (drift and (drift["removed"] or drift["modified"])):
        print("Header changes require compatibility review. See share/nxr-ui/sdk.json", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
