"""Build a relocatable, locally signed Sr3D app without changing the build products it links."""

import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def load_commands(image):
    """Read the runtime dependencies and search paths of one native macOS image."""
    result = subprocess.check_output(["/usr/bin/otool", "-l", image], text=True)
    libraries, paths = [], []
    for block in re.split(r"(?m)^Load command \d+\s*$", result):
        command = re.search(r"\bcmd (LC_\w+)", block)
        if not command:
            continue
        kind = command.group(1)
        if kind == "LC_RPATH":
            paths.append(re.search(r"path (.+?) \(offset ", block)[1])
        elif kind in ("LC_LOAD_DYLIB", "LC_LOAD_WEAK_DYLIB", "LC_REEXPORT_DYLIB",
                      "LC_LOAD_UPWARD_DYLIB"):
            name = re.search(r"name (.+?) \(offset ", block)[1]
            if not name.startswith(("/System/", "/usr/lib/")):
                libraries.append(name)
    return libraries, paths


def copy_notices(library, resources):
    """Carry the runtime package's installed notices alongside the copied library."""
    prefix = library.parent.parent
    for file in prefix.iterdir():
        if file.is_file() and file.stem.lower() in {"license", "copying", "notice", "patents"}:
            folder = resources / "Notices" / prefix.parent.name / prefix.name
            folder.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(file, folder / file.name)


def embed(executable, contents):
    """Copy and rebase the transitive library graph, never editing a dependency in place."""
    frameworks = contents / "Frameworks"
    frameworks.mkdir()
    staged = contents / "MacOS" / executable.name
    staged.parent.mkdir()
    pending = [(executable, staged, [])]
    # OIDN loads device modules by name. They are absent from the Mach-O load graph.
    linked, paths = load_commands(executable)
    oidn = next((Path(item).name for item in linked
                 if Path(item).name.startswith("libOpenImageDenoise.")), None)
    sdk = None
    if oidn:
        sdk = next((Path(folder) for folder in paths if (Path(folder) / oidn).is_file()), None)
        if sdk is None:
            raise RuntimeError("Missing OIDN runtime in the executable's search paths")
        suffix = (sdk / oidn).resolve().name[len("libOpenImageDenoise"):]
        for device in ("cpu", "metal"):
            module = sdk / ("libOpenImageDenoise_device_" + device + suffix)
            if module.is_file():
                pending.insert(0, (module, frameworks / module.name, [sdk]))
            elif device == "cpu":
                raise RuntimeError(f"Missing OIDN CPU plugin {module}")
        notices = contents / "Resources/Notices/OpenImageDenoise"
        notices.mkdir(parents=True, exist_ok=True)
        for file in (sdk.parent / "doc").glob("*.txt"):
            shutil.copyfile(file, notices / file.name)
    sources = {}
    while pending:
        source, target, inherited = pending.pop()
        libraries, paths = load_commands(source)
        search = [Path(p.replace("@loader_path", str(source.parent))
                         .replace("@executable_path", str(executable.parent))) for p in paths]
        search.extend(inherited)
        search.append(source.parent)
        if sdk:
            # Share the SDK oneTBB ABI between its device plugin and Sr3D.
            search.insert(0, sdk)
        shutil.copyfile(source, target)
        target.chmod(0o755)
        changes = []
        if target != staged:
            changes.extend(["-id", "@rpath/" + target.name])
            copy_notices(source, contents / "Resources")
        for path in dict.fromkeys(paths):
            if path.startswith("/"):
                changes.extend(["-delete_rpath", path])
        for name in libraries:
            leaf = Path(name).name
            if not leaf.endswith(".dylib"):
                raise RuntimeError(f"Unsupported non-system framework in {source.name}: {name}")
            if name.startswith("@rpath/"):
                choices = [folder / name[len("@rpath/"):] for folder in search]
            else:
                choices = [Path(name.replace("@loader_path", str(source.parent))
                                .replace("@executable_path", str(executable.parent)))]
            library = next((p.resolve() for p in choices if p.is_file()), None)
            if not library or (leaf in sources and sources[leaf] != library):
                raise RuntimeError(f"Missing or conflicting dependency in {source.name}: {name}")
            if leaf not in sources:
                sources[leaf] = library
                pending.append((library, frameworks / leaf, search))
            local = "@executable_path/../Frameworks/" + leaf
            if name != local:
                changes.extend(["-change", name, local])
        if changes:
            subprocess.run(["/usr/bin/install_name_tool", *changes, target], check=True)
        if target != staged:
            sign(target)


def sign(path):
    """Use a local ad hoc signature only. Release credentials are never accessed."""
    subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", "--timestamp=none", path],
                   check=True)


def bundle(executable, assets):
    """Finish and verify the full package before replacing a previous local build."""
    app = executable.parent / "SR3D.app"
    info = assets / "Info.plist"
    metadata = plistlib.loads(info.read_bytes())
    if executable.name != metadata["CFBundleExecutable"]:
        raise RuntimeError("Executable name differs from the bundle metadata")
    if app.is_symlink() or (app.exists() and plistlib.loads(
            (app / "Contents/Info.plist").read_bytes()).get("CFBundleIdentifier")
            != metadata["CFBundleIdentifier"]):
        raise RuntimeError(f"Refusing to overwrite unrelated app: {app}")
    with tempfile.TemporaryDirectory(dir=app.parent, prefix=".sr3d-build-") as directory:
        stage = Path(directory) / app.name
        contents = stage / "Contents"
        shutil.copytree(assets, contents / "Resources/assets", ignore=shutil.ignore_patterns(
            "Info.plist", ".DS_Store"))
        shutil.copyfile(info, contents / "Info.plist")
        embed(executable, contents)
        sign(stage)
        subprocess.run(["/usr/bin/codesign", "--verify", "--deep", "--strict", stage], check=True)
        previous = Path(directory) / "previous.app"
        if app.exists():
            app.rename(previous)
        try:
            stage.rename(app)
        except OSError:
            if previous.exists():
                previous.rename(app)
            raise


if __name__ == "__main__":
    bundle(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
