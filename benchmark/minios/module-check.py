"""Reconfigure one build tree and inspect the linked kernel for stale optional code."""

from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile

from smoke import MINIOS, make


def disable_group(template, group):
    """Toggle only a category gate without changing its stored member choices."""
    source, count = re.subn(rf"(\b{group}\s*=\s*\{{\s*enabled\s*=\s*)true", r"\1false", template)
    if count != 1:
        raise AssertionError(group)
    return source


def check_groups(config, template):
    """Check group boundaries, old board files and rejection of malformed input."""
    argument = f"MODULE_CONFIG={config}"
    config.write_text(template)
    default = make(argument, "list-modules", capture=True)
    report = make(argument, "list-module-groups", capture=True)
    groups = re.findall(r"^\[(\w+)\] on$", report, re.MULTILINE)
    fields = re.findall(r"^\s*(\w+)\s*=\s*(true|false),", template, re.MULTILINE)
    options = [(key, value) for key, value in fields if key != "enabled"]
    if len(groups) != 9 or len(options) != 80:
        raise AssertionError(report)

    compact = ("ARCH=armv6", "MEMORY=192K")
    for override in ((), (argument,)):
        report = make(*compact, *override, "list-module-groups", capture=True)
        active = set(make(*compact, *override, "list-modules", capture=True).split())
        listed = set(re.findall(r"^  (\w+)\s+on$", report, re.MULTILINE))
        expected = set(default.split()) - (set() if override else {"pty", "desktop", "foreground_tools"})
        if active != expected or listed != active:
            raise AssertionError(report)
    print("ARMv6 adaptive module report and board override PASS")

    flat = ", ".join(f"{key} = {value}" for key, value in options)
    config.write_text("MINIOS_MODULES = {" + flat + "}")
    if make(argument, "list-modules", capture=True) != default:
        raise AssertionError("flat and grouped configurations differ")

    new = {"pty", "local_sockets", "mqueue", "symlinks", "named_memory", "named_semaphore", "stdio", "fnmatch", "glob",
           "fat12", "fat16", "nfs", "nfs_write", "usb_storage", "driver_modules", "cp", "rm", "rmdir", "head", "tail", "tee", "printf",
           "locale", "langinfo", "multibyte", "utf8", "wide", "wide_io", "memstream", "c_threads", "assertions",
           "scanf", "float_input", "arithmetic", "inttypes", "libgen", "endian", "identity", "basename", "dirname", "uname", "foreground_tools"}
    legacy = ", ".join(f"{key} = {value}" for key, value in options if key not in new)
    for old in ("MINIOS_MODULES = {" + legacy + "}",
                re.sub(r"\b(?:" + "|".join(sorted(new)) + r")\s*=\s*(?:true|false),", "", template)):
        config.write_text(old)
        if set(make(argument, "list-modules", capture=True).split()) != set(default.split()) - {"fat12", "fat16"}:
            raise AssertionError("legacy configuration changed")

    # Enable every feature for dependency queries only. No external ELF is linked.
    all_on = template.replace("= false,", "= true,")
    for group in groups:
        config.write_text(disable_group(all_on, group))
        summary = make(argument, "list-module-groups", capture=True)
        members = re.search(rf"\[{group}\] off\n([^\[]+)", summary)
        if not members or any("off (group)" not in line for line in members[1].splitlines()):
            raise AssertionError(summary)
        active = set(make(argument, "list-modules", capture=True).split())
        if group == "storage" and active.intersection({"ext2", "ext4", "fat12", "fat16", "fat32", "exfat", "usb_storage"}):
            raise AssertionError(active)
        if group == "formats" and not {"snapshot", "minivol", "tmpfs"} <= active:
            raise AssertionError(active)
        if group in ("networking", "devices", "remote") and any(
                key.startswith(("webdav","nfs")) for key in active):
            raise AssertionError(active)
        if group == "runtime" and {"tail", "basename", "dirname", "uname"} & active:
            raise AssertionError(active)
        if group == "formats" and "usb_storage" in active:
            raise AssertionError(active)
        if group == "devices" and "network" not in active:
            raise AssertionError(active)

    for broken in (template.replace("formats =", "storage =", 1),
                   template.replace("formats =", "other =", 1),
                   re.sub(r"\benabled\s*=", "invalid =", template, count=1),
                   template.replace("= true,", "= 1,", 1),
                   template.replace("= true,", "= true, enabled = true,", 1),
                   template.replace("= true,", "= true, epoll = true,", 1),
                   re.sub(r"\bext4\s*=\s*true,", "", template, count=1),
                   disable_group(template, "formats").replace("ext2", "unknown", 1),
                   template + "\nreturn {}"):
        config.write_text(broken)
        result = subprocess.run([sys.executable, MINIOS / "tools/modules.py", config],
                                capture_output=True, text=True)
        if result.returncode != 1 or not result.stderr or "Traceback" in result.stderr:
            raise AssertionError((broken, result))
    print("Module gates, dependencies, legacy configuration and invalid inputs: PASS", flush=True)


def check_foreground_commands(root, template, config, unpack):
    """Compare the actual foreground image with its options across in-place rebuilds."""
    commands = {"sh", "echo", "cat", "wc", "ls", "env", "pwd", "mkdir", "mv", "cp", "rm",
                "rmdir", "head", "tail", "tee", "printf", "basename", "dirname", "uname"}
    for arch in make("list-archs", capture=True).split():
        if arch == "arm64":
            continue
        settings = (f"ARCH={arch}", f"BUILD={root}", f"MODULE_CONFIG={config}")
        for disabled, expected in (
                ({"identity", "shell"}, commands - {"sh", "uname"}),
                ({"libgen", "stdio"}, commands - {"basename", "dirname", "printf", "tail"}),
                ({"utilities"}, {"sh"}),
                ({"foreground_tools"}, set()),
                (set(), commands)):
            source = template
            for option in disabled:
                source = re.sub(rf"(\b{option}\s*=\s*)true", r"\1false", source)
            config.write_text(source)
            make(*settings, "all")
            listed = set(make(*settings, "list-programs", capture=True).split())
            shipped = {row[0] for row in unpack(root / arch / "system.img", 512 << 10)}
            if shipped != expected | {"hello"} or shipped != listed:
                raise AssertionError((arch, disabled, listed, shipped))
            names = subprocess.check_output(["llvm-nm", "-C", root / arch / "minios.elf"], text=True)
            if ("identity" not in disabled) != ("::kSystemIdentity" in names):
                raise AssertionError((arch, disabled, "kernel identity"))
        print(arch, "foreground command dependencies and restoration PASS", flush=True)


def check(root):
    """Exercise parent switches, independent drivers, a minimal image and restoration."""
    config = root / "modules.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    check_groups(config, template)
    symbols = {
        "identity": "kSystemIdentity",
        "network": "kVirtioNet",
        "desktop": "DispatchGraphics",
        "pty": "OpenPtyDevice",
        "local_sockets": "OpenLocalPair",
        "mqueue": "DispatchMessages",
        "epoll": "DispatchEpoll",
        "select": "SelectDescriptors",
        "named_memory": "AccessSharedMemory",
        "named_semaphore": "ForgetSemaphoreMappings",
        "ext2": "IndirectSector",
        "ext4": "ExtentSector",
        "exfat": "FindExFatFile",
    }
    settings = ("ARCH=arm64", f"BUILD={root}", f"MODULE_CONFIG={config}")
    unpack = runpy.run_path(str(MINIOS / "tools/pack-system.py"))["unpack_base"]
    for disabled in ("c_threads", "assertions", "memstream", "wide_io", "locale", "multibyte", "wide langinfo utf8",
                     "identity libgen endian", "scanf arithmetic inttypes", "float_input", "uname basename dirname",
                     "pty mqueue network tmpfs epoll ext4 exfat fat12 fat16 fat32 named_memory stdio",
                     "local_sockets symlinks printf snapshot minivol entropy io_uring kqueue ext2 profile select named_semaphore fnmatch",
                     "filesystem utilities splice desktop file_locks glob", "@formats @io @networking", "*", ""):
        source = template
        if disabled == "*":
            source = template.replace("= true,", "= false,")
        for key in disabled.split():
            if key.startswith("@"):
                source = disable_group(source, key[1:])
            elif key != "*":
                source = re.sub(rf"(\b{key}\s*=\s*)true", r"\1false", source)
        config.write_text(source)
        enabled = set(make(*settings, "list-modules", capture=True).split())
        if ("libgen" not in enabled and {"basename", "dirname"} & enabled or
                "locale" not in enabled and {"langinfo", "utf8"} & enabled or
                "multibyte" not in enabled and "utf8" in enabled or
                "identity" not in enabled and "uname" in enabled or
                "stdio" not in enabled and {"printf", "tail", "scanf", "wide_io", "memstream"} & enabled or
                "scanf" not in enabled and "float_input" in enabled or
                "network" not in enabled and "host" in enabled or
                "filesystem" not in enabled and enabled.intersection(
                    {"snapshot", "minivol", "ext2", "ext4", "fat32", "exfat"}) or
                "utilities" not in enabled and "cat" in enabled):
            raise AssertionError(enabled)
        make(*settings, "size-check", "user-sdk")
        names = subprocess.check_output(["llvm-nm", "-C", root / "arm64/minios.elf"], text=True)
        for key, symbol in symbols.items():
            if (key in enabled) != (f"::{symbol}" in names):
                raise AssertionError((disabled, key))
        if bool({"fat12", "fat16", "fat32"} & enabled) != ("::FindFatFile" in names):
            raise AssertionError((disabled, "FAT dispatcher"))
        library = root / "arm64/user/libminios-posix.a"
        exports = subprocess.check_output(["llvm-nm", "--defined-only", library], text=True)
        if ("pty" in enabled) != bool(re.search(r" T posix_openpt$", exports, re.M)):
            raise AssertionError((disabled, "posix_openpt"))
        if "pty" not in enabled and "desktop" in enabled:
            raise AssertionError("desktop requires a pseudoterminal")
        if ("local_sockets" in enabled) != bool(re.search(r" T socketpair$", exports, re.M)):
            raise AssertionError((disabled, "socketpair"))
        for name in ("symlink", "symlinkat", "readlink", "readlinkat"):
            if ("symlinks" in enabled) != bool(re.search(rf" T {name}$", exports, re.M)):
                raise AssertionError((disabled, name))
        members = set(subprocess.check_output(["llvm-ar", "t", library], text=True).split())
        if bool({"local_sockets", "network"} & enabled) != ("socket.o" in members):
            raise AssertionError((disabled, "shared socket entry points"))
        if ("network" in enabled) != bool(re.search(r" T minios_sendfileto$", exports, re.M)):
            raise AssertionError((disabled, "minios_sendfileto"))
        for key, obj in (("c_threads", "threads.o"), ("c_threads", "thread-storage.o"),
                         ("assertions", "assertions.o"), ("memstream", "memstream.o"), ("wide_io", "wide-io.o"),
                         ("locale", "locale.o"), ("locale", "locale-byte.o"), ("langinfo", "langinfo.o"),
                         ("wide", "wide.o"), ("wide", "wctype.o"), ("multibyte", "multibyte.o"),
                         ("inttypes", "inttypes.o"), ("arithmetic", "arithmetic.o"), ("scanf", "scanf.o"),
                         ("libgen", "libgen.o"), ("identity", "identity.o"), ("endian", "endian.o"),
                         ("float_input", "scan-float.o"), ("mqueue", "mqueue.o"), ("stdio", "stream.o"), ("stdio", "format.o"),
                         ("stdio", "format-output.o"), ("stdio", "format-float.o"), ("glob", "glob.o"), ("fnmatch", "fnmatch.o")):
            if (key in enabled) != (obj in members):
                raise AssertionError((disabled, key, members))
        programs = make(*settings, "list-programs", capture=True).split()
        packaged = {row[0] for row in unpack(root / "arm64/system.img", 2 << 20)}
        for key in ("basename", "dirname", "uname", "printf", "tail", "head", "tee", "rm", "rmdir", "cp", "nfs", "wc", "mkdir", "sh"):
            if (key in packaged) != (key in programs):
                raise AssertionError((disabled, key, packaged))
            if key == "sh":
                continue
            if (key in enabled) != (key in programs):
                raise AssertionError((disabled, key, programs))
        print(f"Disabled [{disabled}] PASS", flush=True)

    check_foreground_commands(root, template, config, unpack)

    for arch in ("x86", "x64"):
        for active in (True, False):
            source = re.sub(r"(\busb_storage\s*=\s*)false", r"\1true", template) if active else template
            config.write_text(source)
            make(f"ARCH={arch}", f"BUILD={root}", f"MODULE_CONFIG={config}", "all")
            listing = subprocess.check_output(["llvm-nm", "-C", root / arch / "minios.elf"], text=True)
            if ("::UsbSector(" in listing) != active:
                raise AssertionError((arch, active))
            print(arch, "USB linked", active, "PASS", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="minios-modules-") as directory:
        check(Path(directory).resolve())
