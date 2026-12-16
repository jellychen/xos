"""Build the native ExtensionKit executable separately from the portable host library."""

import argparse
from pathlib import Path
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parent


def build(output, arch):
    """Compile the native client only, keeping all storage code in the host process."""
    sdk = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip()
    version = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-version"], text=True)
    if int(version.split(".")[0]) < 26:
        print("The selected SDK lacks generic URL resources. Building only NFSv3.")
        return
    output.parent.mkdir(parents=True, exist_ok=True)
    target = f"{arch}-apple-macosx26.0"
    with tempfile.TemporaryDirectory(prefix="strata-extension-") as temp:
        work = Path(temp)
        objects = []
        for source in (SOURCE.parent / "channel.cc", SOURCE.parent / "client.cc",
                       SOURCE.parent / "endpoint.mm", *sorted(SOURCE.glob("*.mm"))):
            obj = work / (source.stem + ".o")
            flags = ["-fobjc-arc"] if source.suffix == ".mm" else []
            subprocess.run(["xcrun", "clang++", "-target", target, "-isysroot", sdk,
                            "-std=c++20", "-fno-exceptions", "-O2", "-Wall", "-Wextra",
                            "-Werror=protocol", "-fapplication-extension", *flags,
                            "-c", source, "-o", obj], check=True)
            objects.append(obj)
        subprocess.run(["xcrun", "swiftc", "-sdk", sdk, "-target", target, "-O",
                        "-application-extension", "-parse-as-library",
                        "-module-cache-path", work / "swift-modules",
                        "-import-objc-header", SOURCE / "file-system.h",
                        SOURCE / "strata.swift", *objects, "-framework", "FSKit",
                        "-framework", "ExtensionFoundation", "-lc++", "-o", output], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("arch", choices=["arm64", "x86_64"])
    args = parser.parse_args()
    build(args.output, args.arch)
