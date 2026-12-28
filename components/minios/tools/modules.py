"""Validate the boolean MiniOS module table for the standalone build."""

from pathlib import Path
import re
import sys

GROUPS = {
    "storage": ("filesystem", "snapshot", "minivol", "tmpfs", "symlinks"),
    "formats": ("ext2", "ext4", "fat12", "fat16", "fat32", "exfat"),
    "networking": ("network", "host"),
    "remote": ("webdav", "webdav_write", "webdav_locks", "nfs", "nfs_write"),
    "devices": ("desktop", "entropy", "usb_storage", "driver_modules"),
    "io": ("pty", "local_sockets", "mqueue", "select", "epoll", "kqueue", "io_uring", "splice", "file_locks", "named_memory", "named_semaphore"),
    "debug": ("diagnostics", "profile"),
    "runtime": ("loader", "python", "micropython", "stdio", "scanf", "float_input", "arithmetic", "inttypes",
                "locale", "langinfo", "multibyte", "utf8", "wide", "wide_io", "memstream", "c_threads", "assertions",
                "fnmatch", "glob", "libgen", "endian", "identity"),
    "commands": ("shell", "hello", "foreground_tools", "utilities", "echo", "cat", "wc", "ls", "env",
                 "pwd", "mkdir", "mv", "box", "cp", "rm", "rmdir", "head", "tail", "tee", "printf",
                 "basename", "dirname", "uname"),
}
KEYS = {key for members in GROUPS.values() for key in members}
ENTRY = re.compile(r"([a-z_][a-z_0-9]*)\s*=\s*(true|false|\{[^{}]*\})\s*(?:,\s*|$)")


def entries(source, expected, scope):
    """Read literal fields only, rejecting duplicates and partially parsed tables."""
    remaining = source.strip()
    fields = {}
    while remaining:
        match = ENTRY.match(remaining)
        if not match:
            raise ValueError(f"invalid field in {scope} near {remaining[:48]!r}")
        key, value = match.groups()
        if key not in expected or key in fields:
            raise ValueError(f"unknown or repeated option {scope}.{key}")
        fields[key] = value
        remaining = remaining[match.end():]
    # Old board descriptions retain their previous runtime and opt-in services.
    for key in ("pty", "local_sockets", "mqueue", "symlinks", "named_memory", "named_semaphore", "fnmatch", "glob", "stdio", "cp", "rm", "rmdir", "head", "tail", "tee", "printf",
                "scanf", "float_input", "arithmetic", "inttypes",
                "locale", "langinfo", "multibyte", "utf8", "wide", "wide_io", "memstream", "c_threads", "assertions", "libgen", "endian", "identity", "basename", "dirname", "uname", "foreground_tools"):
        if key in expected:
            fields.setdefault(key, "true")
    for key in ("fat12", "fat16", "usb_storage", "driver_modules", "nfs", "nfs_write"):
        if key in expected:
            fields.setdefault(key, "false")
    if missing := set(expected) - fields.keys():
        raise ValueError(f"missing options in {scope}: {sorted(missing)}")
    return fields


def switches(source, expected, scope):
    """Convert a complete table of literal booleans to switches."""
    fields = entries(source, expected, scope)
    for key, value in fields.items():
        if value not in ("true", "false"):
            raise ValueError(f"expected boolean for {scope}.{key}")
    return {key: value == "true" for key, value in fields.items()}


def configuration(path):
    """Accept grouped configurations and existing flat board files without executing Lua."""
    source = re.sub(r"--[^\n]*", "", path.read_text())
    table = re.fullmatch(r"\s*MINIOS_MODULES\s*=\s*\{(.*)\}\s*", source, re.DOTALL)
    if not table:
        raise ValueError("expected MINIOS_MODULES = { ... }")
    if "{" not in table[1]:
        return switches(table[1], KEYS, "MINIOS_MODULES"), set()

    flags = {}
    disabled = set()
    for group, body in entries(table[1], GROUPS, "MINIOS_MODULES").items():
        if not body.startswith("{"):
            raise ValueError(f"expected table for {group}")
        fields = switches(body[1:-1], ("enabled", *GROUPS[group]), group)
        if not fields.pop("enabled"):
            disabled.add(group)
        flags.update(fields)
    return flags, disabled


def resolve(flags, disabled):
    """Apply group gates before individual module dependencies."""
    flags = flags.copy()
    for group in disabled:
        for key in GROUPS[group]:
            flags[key] = False
    if not flags["pty"]:
        flags["desktop"] = False
    if not flags["filesystem"]:
        for key in ("snapshot", "minivol", *GROUPS["formats"]):
            flags[key] = False
    if not any(flags[key] for key in GROUPS["formats"]):
        flags["usb_storage"] = False
    if not flags["fnmatch"]:
        flags["glob"] = False
    if not flags["network"] or not flags["entropy"]:
        flags["nfs"] = False
    if not flags["nfs"]:
        flags["nfs_write"] = False
    if not flags["stdio"]:
        flags["wide_io"] = flags["memstream"] = False
        flags["scanf"] = False
        flags["tail"] = False
        flags["printf"] = False
    if not flags["scanf"]:
        flags["float_input"] = False
    if not flags["locale"]:
        flags["langinfo"] = False
    if not flags["locale"] or not flags["multibyte"]:
        flags["utf8"] = False
    if not flags["libgen"]:
        flags["basename"] = flags["dirname"] = False
    if not flags["identity"]:
        flags["uname"] = False
    if not flags["utilities"]:
        commands = GROUPS["commands"]
        for key in commands[commands.index("utilities") + 1:]:
            flags[key] = False
    if not flags["network"]:
        flags["host"] = False
    if not flags["network"] or not flags["entropy"]:
        flags["webdav"] = False
    if not flags["webdav"]:
        flags["webdav_write"] = False
    if not flags["webdav_write"]:
        flags["webdav_locks"] = False
    return sorted(name for name, enabled in flags.items() if enabled)


def modules(path):
    """Keep the original flat, sorted output used by Make and image builders."""
    return resolve(*configuration(path))


def list_groups(path, excluded=()):
    """Show configured and effective switches, including dependency exclusions."""
    flags, disabled = configuration(path)
    active = set(resolve(flags, disabled)).difference(excluded)
    for group, members in GROUPS.items():
        print(f"[{group}] {'off' if group in disabled else 'on'}")
        for key in members:
            state = "on" if key in active else "off"
            if flags[key] and key not in active:
                if key in excluded:
                    state += " (profile)"
                else:
                    state += " (group)" if group in disabled else " (dependency)"
            print(f"  {key:<14} {state}")


if __name__ == "__main__":
    try:
        if len(sys.argv) >= 3 and sys.argv[2] == "--groups":
            if set(sys.argv[3:]) - KEYS:
                raise ValueError("unknown profile exclusion")
            list_groups(Path(sys.argv[1]), sys.argv[3:])
        elif len(sys.argv) == 2:
            print("valid", *modules(Path(sys.argv[1])))
        else:
            sys.exit("usage: modules.py CONFIG [--groups [EXCLUDED ...]]")
    except (OSError, ValueError) as error:
        sys.exit(str(error))
