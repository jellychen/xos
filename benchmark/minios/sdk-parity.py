"""Compare native SDK exports against the AArch64 library without assuming POSIX compliance."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from smoke import MINIOS, make


def exports(build, arch, declarations):
    """Count only externally defined functions also named in public C headers."""
    make(f"ARCH={arch}", f"BUILD={build}", "user-sdk")
    archive = build / arch / "user" / "libminios-posix.a"
    listing = subprocess.check_output(
        [os.getenv("LLVM_NM", "llvm-nm"), "--defined-only", "--extern-only",
         "--format=posix", str(archive)], text=True)
    names = set(re.findall(r"^(\w+) [TW] ", listing, re.MULTILINE))
    return {name for name in names & declarations if not name.startswith(("MiniOS", "__"))}


def function_index(path):
    """Read the Issue 8 names with parentheses, including optional groups and macros."""
    source = path.read_text(encoding="utf-8")
    names = re.findall(r'<li><a href="\.\./functions/[^"]+"[^>]*><i>(\w+)</i>\(\)</a>', source)
    if len(names) != 1227 or len(set(names)) != len(names) or "<i>1243 Interfaces</i>" not in source:
        raise ValueError("unexpected Issue 8 function index, verify source and edition")
    return set(names)


def main():
    """Show missing exports and fail if a shared descriptor entry point disappears."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--strict", action="store_true", help="Require identical symbol sets")
    parser.add_argument("--list-missing", action="store_true", help="Print missing names")
    parser.add_argument("--index", type=Path, help="Local POSIX.1-2024 idx/functions.html")
    parser.add_argument("--require-index", action="store_true",
                        help="Fail on unmatched index names, including optional entries")
    args = parser.parse_args()
    if args.require_index and not args.index:
        parser.error("--require-index needs --index")
    standard = function_index(args.index) if args.index else set()
    declarations = set()
    for header in (MINIOS / "user/include").rglob("*.h"):
        text = re.sub(r"/\*.*?\*/", "", header.read_text(), flags=re.DOTALL)
        declarations.update(re.findall(r"\b(\w+)\s*\(", text))
    arches = make("list-archs", capture=True).split()
    required = set("open fcntl close dup dup2 read write lseek unlink poll fork waitpid getpid "
                   "sched_yield _exit mkdir rmdir fsync mount umount umount2 "
                   "creat pread pwrite fdatasync getppid truncate ftruncate readv writev "
                   "opendir fdopendir readdir readdir_r dirfd closedir rewinddir seekdir telldir "
                   "pthread_self pthread_equal pthread_create pthread_exit pthread_join pthread_detach "
                   "pthread_attr_init pthread_attr_destroy pthread_attr_getdetachstate "
                   "pthread_attr_setdetachstate pthread_attr_getinheritsched pthread_attr_setinheritsched "
                   "pthread_attr_getschedpolicy pthread_attr_setschedpolicy pthread_attr_getschedparam "
                   "pthread_attr_setschedparam "
                   "strerror strerror_r strsignal "
                   "memcpy memset memmove memccpy memchr memcmp memmem strnlen strlen strncmp strcmp "
                   "strncasecmp strcasecmp strchr strrchr strstr stpcpy strcpy stpncpy strncpy "
                   "strcat strncat strlcpy strlcat strspn strcspn strpbrk strtok_r strtok strcoll "
                   "strxfrm "
                   "isupper islower isalpha isdigit isalnum isblank isspace "
                   "iscntrl isgraph isprint ispunct isxdigit tolower toupper "
                   "strtol strtoul strtoll strtoull atoi atol atoll "
                   "rename renameat chdir fchdir getcwd stat fstat lstat fstatat openat mkdirat unlinkat".split())
    with tempfile.TemporaryDirectory(prefix="minios-sdk-") as build:
        libraries = {arch: exports(Path(build), arch, declarations) for arch in arches}
    reference = libraries["arm64"]
    failed = False
    for arch, names in libraries.items():
        missing = reference - names
        print(f"{arch}: common={len(names & reference)}/{len(reference)} "
              f"missing={len(missing)} extra={len(names - reference)}")
        if standard:
            unmatched = standard - names
            print(f"{arch}: index-names={len(standard & names)}/{len(standard)} "
                  f"unmatched={len(unmatched)} (symbol comparison only)")
            if args.require_index and unmatched:
                failed = True
            if args.list_missing:
                print("Unmatched index names:", " ".join(sorted(unmatched)))
        if args.list_missing and missing:
            print(" ".join(sorted(missing)))
        if required - names:
            print("Missing required calls:", sorted(required - names))
            failed = True
    if failed or (args.strict and any(names != reference for names in libraries.values())):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
