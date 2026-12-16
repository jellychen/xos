#!/usr/bin/env python3
"""Package an xmake build directory or signed PocketFolder.app as a macOS drag-install DMG."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile

from bundle import SOURCE, assemble, run


OUTPUT = SOURCE.parents[1] / "build/pocket-folder/dist"
APP_NAME = "PocketFolder.app"


def image_name(app):
    """Derive the release name from the staged executable, including cross-builds."""
    with (app / "Contents/Info.plist").open("rb") as stream:
        info = plistlib.load(stream)
    if (info.get("CFBundleIdentifier") != "com.xos.pocketfolder" or
            info.get("CFBundleExecutable") != "PocketFolder"):
        raise ValueError("Expected a PocketFolder application bundle")
    version = info.get("CFBundleShortVersionString", "")
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+)*", version):
        raise ValueError("Invalid CFBundleShortVersionString")
    archs = run("lipo", "-archs", app / "Contents/MacOS/PocketFolder").split()
    if not archs or not all(re.fullmatch(r"[a-zA-Z0-9_]+", arch) for arch in archs):
        raise ValueError("Cannot identify the executable architecture")
    arch = "universal" if len(archs) > 1 else archs[0]
    return f"PocketFolder-{version}-macOS-{arch}.dmg"


@contextmanager
def mounted(image, mount, mode):
    """Attach at a unique private path and never detach by a potentially shared volume name."""
    mount.mkdir()
    run("hdiutil", "attach", mode, "-nobrowse", "-noautoopen", "-mountpoint", mount, image)
    try:
        yield mount
    finally:
        run("hdiutil", "detach", mount)


def create_image(root, image):
    """Set Finder's icon bit on the actual volume before compressing and verifying it."""
    temp = image.parent
    writable = temp / "install.dmg"
    run("hdiutil", "create", "-volname", "时光小口袋", "-fs", "HFS+", "-srcfolder", root,
        "-format", "UDRW", writable)
    with mounted(writable, temp / "install", "-readwrite") as mount:
        run("SetFile", "-a", "C", mount)
    run("hdiutil", "convert", writable, "-format", "UDZO", "-imagekey", "zlib-level=9",
        "-o", image)
    run("hdiutil", "verify", image)
    with mounted(image, temp / "verify", "-readonly") as mount:
        if os.readlink(mount / "Applications") != "/Applications":
            raise ValueError("Invalid Applications link in disk image")
        run("codesign", "--verify", "--deep", "--strict", mount / APP_NAME)


def package(source, output, force):
    """Build in isolation and publish atomically only after unmounting the verified image."""
    source = source.resolve()
    output = output.resolve()
    prebuilt = source.suffix == ".app"
    if prebuilt:
        if output == source or source in output.parents:
            raise ValueError("Output directory must be outside the app bundle")
        run("codesign", "--verify", "--deep", "--strict", source)
    elif not (source / "pocket_folder").is_file():
        raise ValueError(f"Expected a signed .app or a directory containing pocket_folder: {source}")

    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output, prefix=".dmg-") as staging:
        temp = Path(staging)
        root = temp / "volume"
        root.mkdir()
        if prebuilt:
            app = root / APP_NAME
            run("ditto", source, app)
        else:
            app = assemble(source, root)

        target = output / image_name(app)
        if not force and target.exists():
            raise FileExistsError(f"{target} already exists. Use --force to replace it.")
        (root / "Applications").symlink_to("/Applications")
        shutil.copyfile(app / "Contents/Resources/PocketFolder.icns", root / ".VolumeIcon.icns")
        image = temp / target.name
        create_image(root, image)
        if force:
            image.replace(target)
        else:
            # Never replace an image published by another build during verification.
            os.link(image, target)
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="xmake target directory or signed .app")
    parser.add_argument("-o", "--output", type=Path, default=OUTPUT, help="destination directory")
    parser.add_argument("--force", action="store_true", help="replace an existing DMG after validation")
    args = parser.parse_args()
    if sys.platform != "darwin":
        parser.error("Packaging requires macOS and Xcode Command Line Tools")
    try:
        print(package(args.source, args.output, args.force))
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.CalledProcessError) as error:
        parser.exit(1, f"DMG packaging failed: {error}\n")
