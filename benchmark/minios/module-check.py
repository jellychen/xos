"""Reconfigure one build tree and inspect the linked kernel for stale optional code."""

from pathlib import Path
import re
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
    if len(groups) != 9 or len(options) != 39:
        raise AssertionError(report)

    flat = ", ".join(f"{key} = {value}" for key, value in options)
    config.write_text("MINIOS_MODULES = {" + flat + "}")
    if make(argument, "list-modules", capture=True) != default:
        raise AssertionError("flat and grouped configurations differ")

    legacy = ", ".join(f"{key} = {value}" for key, value in options if key != "named_memory")
    for old in ("MINIOS_MODULES = {" + legacy + "}",
                re.sub(r"\bnamed_memory\s*=\s*true,", "", template)):
        config.write_text(old)
        if make(argument, "list-modules", capture=True) != default:
            raise AssertionError("missing default for legacy shared memory configuration")

    # Enable every feature for dependency queries only. No external ELF is linked.
    all_on = template.replace("= false,", "= true,")
    for group in groups:
        config.write_text(disable_group(all_on, group))
        summary = make(argument, "list-module-groups", capture=True)
        members = re.search(rf"\[{group}\] off\n([^\[]+)", summary)
        if not members or any("off (group)" not in line for line in members[1].splitlines()):
            raise AssertionError(summary)
        active = set(make(argument, "list-modules", capture=True).split())
        if group == "storage" and active.intersection({"ext2", "ext4", "fat32", "exfat"}):
            raise AssertionError(active)
        if group == "formats" and not {"snapshot", "minivol", "tmpfs"} <= active:
            raise AssertionError(active)
        if group in ("networking", "devices", "remote") and any(
                key.startswith("webdav") for key in active):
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


def check(root):
    """Exercise parent switches, independent drivers, a minimal image and restoration."""
    config = root / "modules.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    check_groups(config, template)
    symbols = {
        "network": "kVirtioNet",
        "desktop": "DispatchGraphics",
        "epoll": "DispatchEpoll",
        "named_memory": "AccessSharedMemory",
        "ext2": "IndirectSector",
        "ext4": "ExtentSector",
        "exfat": "FindExFatFile",
        "fat32": "FindFatFile",
    }
    settings = ("ARCH=arm64", f"BUILD={root}", f"MODULE_CONFIG={config}")
    for disabled in ("network tmpfs epoll ext4 exfat fat32 named_memory",
                     "snapshot minivol entropy io_uring kqueue ext2 profile select",
                     "filesystem utilities splice desktop file_locks", "@formats @io @networking", "*", ""):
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
        if ("network" not in enabled and "host" in enabled or
                "filesystem" not in enabled and enabled.intersection(
                    {"snapshot", "minivol", "ext2", "ext4", "fat32", "exfat"}) or
                "utilities" not in enabled and "cat" in enabled):
            raise AssertionError(enabled)
        make(*settings, "size-check", "user-sdk")
        names = subprocess.check_output(["llvm-nm", "-C", root / "arm64/minios.elf"], text=True)
        for key, symbol in symbols.items():
            if (key in enabled) != (f"::{symbol}" in names):
                raise AssertionError((disabled, key))
        print(f"Disabled [{disabled}] PASS", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="minios-modules-") as directory:
        check(Path(directory).resolve())
