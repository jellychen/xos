"""Exercise SetupMan with independent readers and a disposable application tree."""

import ctypes
from io import BytesIO
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory
import zipfile
import zlib


def run(*args, success=True, cwd=None):
    """Require a successful command or an expected nonzero diagnostic."""
    result = subprocess.run(args, capture_output=True, timeout=60, check=False, cwd=cwd)
    if (result.returncode == 0) != success:
        raise AssertionError((args, result.returncode, result.stdout, result.stderr))
    return result.stdout.decode("utf-8").splitlines()


def icons(folder):
    """Construct a valid PNG and wrap it in native ICO and ICNS containers."""
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data)))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", 128, 128, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress((b"\0" + b"\x28\x58\xdf\xff" * 128) * 128)) +
           chunk(b"IEND", b""))
    (folder / "app.png").write_bytes(png)
    (folder / "app.ico").write_bytes(
        struct.pack("<HHHBBBBHHII", 0, 1, 1, 128, 128, 0, 0, 1, 32, len(png), 22) + png)
    (folder / "app.icns").write_bytes(
        struct.pack(">4sI4sI", b"icns", len(png) + 16, b"ic07", len(png) + 8) + png)


def check_mac(folder, output):
    """Validate plist escaping, resource placement, UTF-8 and Unix execute bits."""
    with zipfile.ZipFile(output / "org.test.orbit-2.3.4.app.zip") as archive:
        assert archive.testzip() is None
        base = "Orbit & Co.app/Contents/"
        info = plistlib.loads(archive.read(base + "Info.plist"))
        assert info["CFBundleName"] == "Orbit & Co"
        assert info["CFBundleExecutable"] == "orbit"
        assert info["CFBundleIdentifier"] == "org.test.orbit"
        assert info["CFBundleShortVersionString"] == "2.3.4"
        icon = base + "Resources/" + info["CFBundleIconFile"]
        assert archive.read(icon) == (folder / "app.icns").read_bytes()
        assert archive.getinfo(base + "MacOS/orbit").external_attr >> 16 == 0o100755
        assert archive.read(base + "MacOS/资源/empty") == b""
        assert archive.getinfo(base + "MacOS/资源/cache/").is_dir()


def check_deb(folder, output):
    """Read each ar header before delegating tar and gzip integrity checks."""
    deb = output / "org.test.orbit-2.3.4-amd64.deb"
    archive = BytesIO(deb.read_bytes())
    assert archive.read(8) == b"!<arch>\n"
    members = {}
    for name in ("debian-binary", "control.tar.gz", "data.tar.gz"):
        header = archive.read(60)
        assert header[:16].decode().strip() == name and header[58:] == b"\x60\n"
        size = int(header[48:58])
        members[name] = archive.read(size)
        if size % 2:
            assert archive.read(1) == b"\n"
    assert not archive.read() and members["debian-binary"] == b"2.0\n"
    with tarfile.open(fileobj=BytesIO(members["control.tar.gz"])) as control:
        metadata = control.extractfile("./control").read().decode()
        for line in ("Package: org.test.orbit", "Version: 2.3.4", "Architecture: amd64"):
            assert line in metadata.splitlines()
    with tarfile.open(fileobj=BytesIO(members["data.tar.gz"])) as data:
        root = "./opt/org.test.orbit/"
        assert data.getmember(root + "orbit").mode == 0o755
        long_name = "资源/" + "x" * 110
        assert data.extractfile(root + long_name).read() == (folder / "app" / long_name).read_bytes()
        launcher = data.extractfile("./usr/share/applications/org.test.orbit.desktop").read()
        assert b'Exec="/opt/org.test.orbit/orbit"' in launcher and b"Icon=org.test.orbit" in launcher
        assert data.extractfile("./usr/share/pixmaps/org.test.orbit.png").read() == (
            folder / "app.png").read_bytes()
    if shutil.which("dpkg-deb"):
        run("dpkg-deb", "--info", deb)
        run("dpkg-deb", "--contents", deb)


def check_windows(folder, output):
    """Install without modifying the real desktop and check destination protection."""
    installer = output / "org.test.orbit-2.3.4-setup.exe"
    assert ctypes.windll.shell32.ExtractIconExW(str(installer), -1, None, None, 0) == 1
    with zipfile.ZipFile(installer) as archive:
        assert archive.testzip() is None
        assert b"desktop=false" in archive.read("setupman.ini")
        assert b"start_menu=false" in archive.read("setupman.ini")
        assert archive.getinfo("app/orbit.exe").compress_type == zipfile.ZIP_DEFLATED
    destination = folder / "选定 目录"
    destination.mkdir()
    run(installer, "--silent", "--dir", destination)
    assert (destination / ".setupman.ico").read_bytes() == (folder / "app.ico").read_bytes()
    assert (destination / "资源/empty").read_bytes() == b""
    assert (destination / "资源/cache").is_dir()
    assert (destination / "orbit.exe").read_bytes() == (folder / "app/orbit.exe").read_bytes()
    (destination / "keep").write_bytes(b"mine")
    run(installer, "--silent", "--dir", destination, success=False)
    assert (destination / "keep").read_bytes() == b"mine"
    run(installer, "--silent")
    assert (folder / "默认目录/orbit.exe").is_file()
    assert not list(folder.glob(".setupman-*"))


def check_common_icon(tool, project, settings, output):
    """Check all native containers generated from one shared PNG."""
    shared = (settings.replace("icon=app.ico\n", "").replace("icon=app.icns\n", "")
              .replace("icon=app.png\n", "").replace("[app]", "[app]\nicon=app.png"))
    shared += """
theme=dark
[windows.zh]
title=安装 {name}
[windows.en]
title=Welcome to {name}
"""
    project.write_text(shared, encoding="utf-8")
    run(tool, "build", project)
    with zipfile.ZipFile(output / "org.test.orbit-2.3.4.app.zip") as archive:
        icon = archive.read("Orbit & Co.app/Contents/Resources/AppIcon.icns")
        assert icon[:4] == b"icns" and int.from_bytes(icon[4:8], "big") == len(icon)
        assert b"ic10" in icon and icon[16:20] == b"\x89PNG"
    check_deb(project.parent, output)
    if os.name == "nt":
        installer = output / "org.test.orbit-2.3.4-setup.exe"
        with zipfile.ZipFile(installer) as archive:
            icon = archive.read("setupman.ico")
            metadata = archive.read("setupman.ini").decode()
            assert "theme=dark" in metadata and "安装 {name}" in metadata
            assert "Welcome to {name}" in metadata
            assert struct.unpack_from("<HHH", icon) == (0, 1, 7)
            for index, size in enumerate((16, 24, 32, 48, 64, 128, 256)):
                offset = struct.unpack_from("<I", icon, 6 + index * 16 + 12)[0]
                assert icon[offset:offset + 4] == b"\x89PNG"
                assert struct.unpack_from(">II", icon, offset + 16) == (size, size)
        destination = project.parent / "common-icon"
        run(installer, "--silent", "--dir", destination)
        assert (destination / ".setupman.ico").read_bytes() == icon
        project.write_text(shared.replace("theme=dark", "theme=blue"), encoding="utf-8")
        run(tool, "build", project, "windows", success=False)
        assert zipfile.is_zipfile(installer)


def check_cli(tool, folder):
    """Use direct arguments, a one-line project, and a temporary release override."""
    project = folder / "setupman.ini"
    project.write_text("linux=app/orbit\n", encoding="utf-8")
    outputs = run(tool, "build", cwd=folder)
    assert [Path(path).name for path in outputs] == ["local.orbit-1.0.0-amd64.deb"]
    args = ["--macos", "app/orbit", "--linux", "app/orbit"]
    if os.name == "nt":
        args += ["--windows", "app/orbit.exe", "--theme", "dark", "--no-desktop"]
    outputs = run(tool, "build", *args, "--icon", "app.png", "--version", "2.0",
                  "--output", "output with space", cwd=folder)
    assert len(outputs) == (3 if os.name == "nt" else 2)
    assert all(Path(path).is_file() for path in outputs)
    if os.name == "nt":
        with zipfile.ZipFile(outputs[0]) as installer:
            assert installer.namelist() == ["setupman.ini", "app/orbit.exe", "setupman.ico"]
            assert b"theme=dark" in installer.read("setupman.ini")
            assert b"desktop=false" in installer.read("setupman.ini")
    settings = "macos=app/orbit\n[windows.en]\ntitle=Install {name}\n"
    project.write_text(settings, encoding="utf-8")
    outputs = run(tool, "build", "--version", "2.2.0", "--with-files", cwd=folder)
    with zipfile.ZipFile(outputs[0]) as archive:
        assert "orbit.app/Contents/MacOS/资源/empty" in archive.namelist()
        assert "2.2.0" in outputs[0]
    assert project.read_text(encoding="utf-8") == settings
    run(tool, "build", "--unknown", "value", cwd=folder, success=False)
    run(tool, "build", "--windows", cwd=folder, success=False)
    run(tool, "build", "--macos", "app/orbit", "--linux", "missing", cwd=folder, success=False)


def check(tool, folder):
    """Build all supported targets from a directory unrelated to the working directory."""
    project = folder / "project.ini"
    output = folder / "packages"
    run(tool, "init", project)
    run(tool, "init", project, success=False)
    assert "windows=" in project.read_text(encoding="utf-8")
    app = folder / "app"
    (app / "资源/cache").mkdir(parents=True)
    (app / "资源/empty").touch()
    (app / "资源" / ("x" * 110)).write_bytes(bytes(range(256)) * 1031)
    (app / "orbit").write_bytes(b"#!/bin/sh\nexit 0\n")
    icons(folder)
    settings = """[app]
name=Orbit & Co
id=org.test.orbit
version=2.3.4
output=packages
[linux]
source=app
entry=orbit
icon=app.png
architecture=amd64
[macos]
source=app
entry=orbit
icon=app.icns
format=zip
"""
    if os.name == "nt":
        shutil.copyfile(tool, app / "orbit.exe")
        settings += f"""[windows]
source=app
entry=orbit.exe
icon=app.ico
directory={folder / '默认目录'}
desktop=false
start_menu=false
"""
    project.write_text(settings, encoding="utf-8-sig")
    check_cli(tool, folder)
    run(tool, "build", project)
    check_mac(folder, output)
    check_deb(folder, output)
    if os.name == "nt":
        check_windows(folder, output)
    check_common_icon(tool, project, settings, output)
    if sys.platform == "darwin":
        for fmt in ("dmg", "pkg"):
            project.write_text(settings.replace("format=zip", "format=" + fmt), encoding="utf-8")
            run(tool, "build", project, "macos")
            path = output / ("org.test.orbit-2.3.4." + fmt)
            if fmt == "dmg":
                run("hdiutil", "verify", path)
            else:
                run("pkgutil", "--payload-files", path)
    else:
        project.write_text(settings.replace("format=zip", "format=dmg"), encoding="utf-8")
        run(tool, "build", project, "macos", success=False)
    for key, value in (("entry=orbit", "entry=../orbit"), ("entry=orbit", "entry=missing"),
                       ("output=packages", "output=app/dist"), ("app.png", "app.icns"),
                       ("org.test.orbit", "bad/name")):
        project.write_text(settings.replace(key, value), encoding="utf-8")
        run(tool, "build", project, "linux", success=False)
    assert not list(output.glob(".setupman-*"))
    check_deb(folder, output)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="setupman-") as scratch:
        root = Path(scratch) / "测试 工程"
        root.mkdir()
        check(Path(sys.argv[1]).resolve(), root)
    print("SetupMan package checks passed.")
