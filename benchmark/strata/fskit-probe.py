"""Package the strict FSKit benchmark with the production native module on macOS."""

import argparse
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile


SOURCE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOURCE / "app/pocket-folder/platform/macos"))
from bundle import embed_filesystem, run


def assemble(build, output):
    """Use a distinct host identifier so this test cannot replace PocketFolder."""
    if not (build / "StrataFS").is_file():
        raise FileNotFoundError("Build strata_fskit with a macOS 26 SDK first")
    output.mkdir(parents=True, exist_ok=True)
    target = output / "StrataProbe.app"
    if target.exists():
        raise FileExistsError(target)
    with tempfile.TemporaryDirectory(dir=output) as scratch:
        temp = Path(scratch)
        app = temp / target.name
        contents = app / "Contents"
        binary = contents / "MacOS/StrataProbe"
        binary.parent.mkdir(parents=True)
        shutil.copy2(build / "strata_mount_copy", binary)
        host = {"CFBundleName": "StrataProbe", "CFBundleExecutable": "StrataProbe",
                "CFBundleIdentifier": "com.xos.strataprobe", "CFBundlePackageType": "APPL",
                "CFBundleVersion": "1", "CFBundleShortVersionString": "0.1.0",
                "LSMinimumSystemVersion": "26.0", "LSBackgroundOnly": True}
        (contents / "Info.plist").write_bytes(plistlib.dumps(host))
        embed_filesystem(build, app, temp)
        run("codesign", "--verify", "--deep", "--strict", app)
        app.rename(target)
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(assemble(args.build.resolve(), args.output.resolve()))
