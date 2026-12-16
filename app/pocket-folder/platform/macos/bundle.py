"""Assemble a locally signed PocketFolder.app from an xmake release directory."""

import argparse
import os
import re
import plistlib
import xml.etree.ElementTree as ET
from pathlib import Path
import shutil
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parents[2]
MODULE = SOURCE.parents[1] / "components/strata/platform/macos/native/extension"
IDENTITY = os.environ.get("POCKET_SIGN_IDENTITY", "-")


def run(*args):
    """Run one packaging tool and stop on any incomplete transformation."""
    return subprocess.check_output(args, text=True)


def make_icon(resources, temp):
    """Compile the existing PocketFolder artwork into standard Retina icon slots."""
    art = SOURCE / "assets/images/pocket-folder.png"
    icons = temp / "PocketFolder.iconset"
    icons.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale, suffix in ((1, ""), (2, "@2x")):
            pixels = str(size * scale)
            image = icons / f"icon_{size}x{size}{suffix}.png"
            run("sips", "-z", pixels, pixels, art, "--out", image)
    run("iconutil", "-c", "icns", icons, "-o", resources / "PocketFolder.icns")


def copy_runtime(build, destination):
    """Copy the dependency closure and bind local libraries to the loader directory."""
    pending = [(build / "pocket_folder", "PocketFolder")]
    copied = {}
    while pending:
        source, name = pending.pop()
        if name in copied:
            if copied[name] != source.resolve():
                raise ValueError(f"Conflicting library paths for {name}")
            continue
        copied[name] = source.resolve()
        binary = destination / name
        shutil.copyfile(source, binary)
        binary.chmod(0o755)
        libraries = run("otool", "-L", binary).splitlines()[1:]
        changes = []
        if name.endswith(".dylib"):
            libraries = libraries[1:]  # LC_ID_DYLIB, not an input.
            changes.extend(["-id", "@loader_path/" + name])
        for line in libraries:
            link = line.strip().split(" (compatibility version", 1)[0]
            if link.startswith(("/usr/lib/", "/System/Library/")):
                continue
            dependency = Path(link)
            if link.startswith(("@rpath/", "@loader_path/", "@executable_path/")):
                dependency = source.parent / dependency.name
            if not dependency.is_absolute() or not dependency.is_file():
                raise FileNotFoundError(f"Cannot resolve {link} for {source}")
            pending.append((dependency, dependency.name))
            local = "@loader_path/" + dependency.name
            if link != local:
                changes.extend(["-change", link, local])
        if changes:
            run("install_name_tool", *changes, binary)
        if name.endswith(".dylib"):
            run("codesign", "--force", "--sign", IDENTITY, binary)


def sign_bundle(bundle, entitlements, temp, team, profile):
    """Sign nested components inside out. Profiles are only supplied for real identities."""
    if profile:
        shutil.copyfile(profile, bundle / "Contents/embedded.provisionprofile")
    if team:
        info = plistlib.loads((bundle / "Contents/Info.plist").read_bytes())
        entitlements["com.apple.developer.team-identifier"] = team
        entitlements["com.apple.application-identifier"] = team + "." + info["CFBundleIdentifier"]
    claims = temp / (bundle.stem + ".entitlements")
    claims.write_bytes(plistlib.dumps(entitlements))
    run("codesign", "--force", "--sign", IDENTITY, "--entitlements", claims,
        "--generate-entitlement-der", bundle)


def embed_filesystem(build, app, temp):
    """Embed a native ExtensionKit module without raising the host deployment target."""
    executable = build / "StrataFS"
    if not executable.is_file():
        print("StrataFS was not built. This bundle uses NFSv3.")
        run("codesign", "--force", "--sign", IDENTITY, app)
        return
    team = os.environ.get("POCKET_TEAM_ID", "")
    if IDENTITY != "-" and not re.fullmatch("[A-Z0-9]{10}", team):
        raise ValueError("POCKET_TEAM_ID must identify the team signing both components")
    if IDENTITY == "-" and team:
        raise ValueError("Set POCKET_SIGN_IDENTITY for a team-signed bundle")
    group = (team + ".strata") if team else "group.com.xos.pocketfolder"
    contents = app / "Contents"
    host_path = contents / "Info.plist"
    host = plistlib.loads(host_path.read_bytes())
    module = contents / "Extensions/StrataFS.appex"
    folder = module / "Contents"
    (folder / "MacOS").mkdir(parents=True)
    shutil.copy2(executable, folder / "MacOS/StrataFS")
    definition = plistlib.loads((MODULE / "Info.plist").read_bytes())
    definition["CFBundleIdentifier"] = host["CFBundleIdentifier"] + ".strata"
    for field in ("CFBundleVersion", "CFBundleShortVersionString"):
        definition[field] = host[field]
    definition["StrataAppGroup"] = host["StrataAppGroup"] = group
    host["StrataModuleIdentifier"] = definition["CFBundleIdentifier"]
    host_path.write_bytes(plistlib.dumps(host))
    (folder / "Info.plist").write_bytes(plistlib.dumps(definition))
    groups = {"com.apple.security.application-groups": [group]}
    claims = plistlib.loads((MODULE / "StrataFS.entitlements").read_bytes())
    claims.update(groups)
    sign_bundle(module, claims, temp, team, os.environ.get("POCKET_FSKIT_PROFILE"))
    sign_bundle(app, groups, temp, team, os.environ.get("POCKET_APP_PROFILE"))


def assemble(build, output):
    """Publish only a verified bundle and never overwrite an existing app."""
    output.mkdir(parents=True, exist_ok=True)
    target = output / "PocketFolder.app"
    if target.exists():
        raise FileExistsError(target)
    with tempfile.TemporaryDirectory(dir=output) as staging:
        temp = Path(staging)
        app = temp / target.name
        contents = app / "Contents"
        binaries = contents / "MacOS"
        resources = contents / "Resources"
        binaries.mkdir(parents=True)
        shutil.copyfile(SOURCE / "platform/macos/Info.plist", contents / "Info.plist")
        shutil.copytree(SOURCE / "assets", resources / "assets")
        for locale, catalog in (("zh-Hans", "zh"), ("en", "en")):
            strings = ET.parse(SOURCE / f"assets/strings/{catalog}.xml")
            name = strings.find(".//String[@id='app']").attrib["value"]
            folder = resources / f"{locale}.lproj"
            folder.mkdir()
            with (folder / "InfoPlist.strings").open("wb") as labels:
                plistlib.dump({"CFBundleName": name, "CFBundleDisplayName": name}, labels,
                              fmt=plistlib.FMT_BINARY)
        make_icon(resources, temp)
        copy_runtime(build.resolve(), binaries)
        embed_filesystem(build.resolve(), app, temp)
        run("codesign", "--verify", "--deep", "--strict", app)
        app.rename(target)
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(assemble(args.build, args.output))
