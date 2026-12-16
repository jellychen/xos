"""Compare native SDK exports against the AArch64 library without assuming POSIX compliance."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from smoke import MINIOS, make


NETWORK_FUNCTIONS = set((
    "inet_addr inet_ntoa inet_ntop inet_pton htons htonl ntohs ntohl "
    "setprotoent getprotoent endprotoent getprotobyname getprotobynumber "
    "setservent getservent endservent getservbyname getservbyport "
    "getaddrinfo getnameinfo freeaddrinfo gai_strerror"
).split())
NETWORK_OBJECTS = {"in6addr_any", "in6addr_loopback"}


def exports(build, arch, declarations, config=None, network=True):
    """Count only externally defined functions also named in public C headers."""
    settings = [f"ARCH={arch}", f"BUILD={build}"]
    if config:
        settings.append(f"MODULE_CONFIG={config}")
    make(*settings, "user-sdk")
    archive = build / arch / "user" / "libminios-posix.a"
    listing = subprocess.check_output(
        [os.getenv("LLVM_NM", "llvm-nm"), "--defined-only", "--extern-only",
         "--format=posix", str(archive)], text=True)
    names = set(re.findall(r"^(\w+) [TW] ", listing, re.MULTILINE))
    objects = set(re.findall(r"^(\w+) [RDB] ", listing, re.MULTILINE))
    present = (objects & NETWORK_OBJECTS) | (names & NETWORK_FUNCTIONS)
    expected = NETWORK_OBJECTS | NETWORK_FUNCTIONS if network else set()
    if present != expected:
        raise AssertionError((arch, "network exports", sorted(expected ^ present)))
    return {name for name in names & declarations if not name.startswith(("MiniOS", "__"))}


def check_network_switch(build, arches, declarations, baseline):
    """Rebuild the same archives with networking removed and then restored."""
    config = build / "network.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    disabled, count = re.subn(r"(\bnetworking\s*=\s*\{\s*enabled\s*=\s*)true", r"\1false", template)
    if count != 1:
        raise ValueError("expected one enabled networking group")
    for enabled in (False, True):
        config.write_text(template if enabled else disabled)
        for arch in arches:
            names = exports(build, arch, declarations, config, enabled)
            if enabled and names != baseline[arch]:
                raise AssertionError((arch, "SDK restoration", sorted(names ^ baseline[arch])))
            print(arch, "network on" if enabled else "network off", "PASS")


def check_named_memory_switch(build, arches, declarations, baseline):
    """Trim just the named object API and verify a full archive rebuild restores it."""
    config = build / "memory.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    disabled, count = re.subn(r"(\bnamed_memory\s*=\s*)true", r"\1false", template)
    if count != 1:
        raise ValueError("expected one named memory option")
    for enabled in (False, True):
        config.write_text(template if enabled else disabled)
        for arch in arches:
            names = exports(build, arch, declarations, config)
            expected = baseline[arch] if enabled else baseline[arch] - {"shm_open", "shm_unlink"}
            if names != expected:
                raise AssertionError((arch, "named memory exports", sorted(names ^ expected)))
            print(arch, "named memory on" if enabled else "named memory off", "PASS")


def function_index(path):
    """Read the Issue 8 names with parentheses, including optional groups and macros."""
    source = path.read_text(encoding="utf-8")
    names = re.findall(r'<li><a href="\.\./functions/[^"]+"[^>]*><i>(\w+)</i>\(\)</a>', source)
    if len(names) != 1227 or len(set(names)) != len(names) or "<i>1243 Interfaces</i>" not in source:
        raise ValueError("unexpected Issue 8 function index, verify source and edition")
    return set(names)


def report_headers(libraries, headers):
    """Share one table across targets only when their missing names are identical."""
    targets = {}
    for arch, names in libraries.items():
        missing = frozenset(libraries["arm64"] - names)
        if missing:
            targets.setdefault(missing, []).append(arch)
    for missing, arches in targets.items():
        groups = {}
        for name in sorted(missing):
            owners = ", ".join(path for path, names in headers.items() if name in names)
            groups.setdefault(owners, []).append(name)
        print("Targets:", ", ".join(arches))
        for path, names in sorted(groups.items(), key=lambda item: -len(item[1])):
            print("|", path, "|", len(names), "|", ", ".join(names), "|")


def main():
    """Show missing exports and fail if a shared descriptor entry point disappears."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-network", action="store_true",
                        help="Verify network functions and IPv6 constants disappear and return")
    parser.add_argument("--check-named-memory", action="store_true",
                        help="Verify independent removal and restoration of named shared memory")
    parser.add_argument("--strict", action="store_true", help="Require identical symbol sets")
    parser.add_argument("--list-missing", action="store_true", help="Print missing names")
    parser.add_argument("--group-missing", action="store_true",
                        help="Group missing AArch64 exports by target set and public header")
    parser.add_argument("--index", type=Path, help="Local POSIX.1-2024 idx/functions.html")
    parser.add_argument("--require-index", action="store_true",
                        help="Fail on unmatched index names, including optional entries")
    args = parser.parse_args()
    if args.require_index and not args.index:
        parser.error("--require-index needs --index")
    standard = function_index(args.index) if args.index else set()
    root = MINIOS / "user/include"
    headers = {}
    for header in sorted(root.rglob("*.h")):
        text = re.sub(r"/\*.*?\*/", "", header.read_text(), flags=re.DOTALL)
        headers[str(header.relative_to(root))] = set(re.findall(r"\b(\w+)\s*\(", text))
    declarations = set().union(*headers.values())
    arches = make("list-archs", capture=True).split()
    required = set("open fcntl close dup dup2 read write lseek unlink poll fork _Fork pthread_atfork waitpid getpid "
                   "sched_yield _exit mkdir rmdir fsync mount umount umount2 "
                   "creat pread pwrite fdatasync getppid truncate ftruncate readv writev "
                   "opendir fdopendir readdir readdir_r dirfd closedir rewinddir seekdir telldir "
                   "pthread_self pthread_equal pthread_create pthread_exit pthread_join pthread_detach "
                   "pthread_attr_init pthread_attr_destroy pthread_attr_getdetachstate "
                   "pthread_attr_setdetachstate pthread_attr_getinheritsched pthread_attr_setinheritsched "
                   "pthread_attr_getschedpolicy pthread_attr_setschedpolicy pthread_attr_getschedparam "
                   "pthread_attr_setschedparam "
                   "pthread_barrier_destroy pthread_barrier_init pthread_barrier_wait "
                   "pthread_barrierattr_destroy pthread_barrierattr_getpshared "
                   "pthread_barrierattr_init pthread_barrierattr_setpshared pthread_cond_broadcast "
                   "pthread_cond_clockwait pthread_cond_destroy pthread_cond_init "
                   "pthread_cond_signal pthread_cond_timedwait pthread_cond_wait "
                   "pthread_condattr_destroy pthread_condattr_getclock pthread_condattr_getpshared "
                   "pthread_condattr_init pthread_condattr_setpshared "
                   "pthread_condattr_setclock pthread_mutex_clocklock pthread_mutex_destroy "
                   "pthread_mutex_init pthread_mutex_lock pthread_mutex_timedlock "
                   "pthread_mutex_trylock pthread_mutex_unlock pthread_mutexattr_destroy "
                   "pthread_mutexattr_getpshared pthread_mutexattr_gettype pthread_mutexattr_init "
                   "pthread_mutexattr_setpshared pthread_mutexattr_settype "
                   "clock_gettime clock_getres nanosleep clock_nanosleep "
                   "sem_init sem_destroy sem_getvalue sem_post sem_wait sem_trywait "
                   "sem_timedwait sem_clockwait "
                   "sysconf pthread_key_create pthread_key_delete pthread_setspecific pthread_getspecific "
                   "pthread_getschedparam pthread_setschedparam sched_getcpu sched_getparam "
                   "sched_setparam sched_getscheduler sched_setscheduler sched_get_priority_min "
                   "sched_get_priority_max sched_rr_get_interval "
                   "pthread_cancel pthread_setcancelstate pthread_setcanceltype pthread_testcancel "
                   "pthread_once pthread_rwlock_clockrdlock pthread_rwlock_clockwrlock "
                   "pthread_rwlock_destroy pthread_rwlock_init pthread_rwlock_rdlock "
                   "pthread_rwlock_timedrdlock pthread_rwlock_timedwrlock pthread_rwlock_tryrdlock "
                   "pthread_rwlock_trywrlock pthread_rwlock_unlock pthread_rwlock_wrlock "
                   "pthread_rwlockattr_destroy pthread_rwlockattr_getpshared "
                   "pthread_rwlockattr_init pthread_rwlockattr_setpshared "
                   "strerror strerror_r strsignal "
                   "memcpy memset memmove memccpy memchr memcmp memmem strnlen strlen strncmp strcmp "
                   "strncasecmp strcasecmp strchr strrchr strstr stpcpy strcpy stpncpy strncpy "
                   "strcat strncat strlcpy strlcat strspn strcspn strpbrk strtok_r strtok strcoll "
                   "malloc free realloc calloc aligned_alloc posix_memalign strdup strndup "
                   "getenv setenv putenv unsetenv clearenv mmap mprotect munmap mlock munlock msync "
                   "shm_open shm_unlink "
                   "strxfrm "
                   "isupper islower isalpha isdigit isalnum isblank isspace "
                   "iscntrl isgraph isprint ispunct isxdigit tolower toupper "
                   "strtol strtoul strtoll strtoull atoi atol atoll "
                   "rename renameat chdir fchdir getcwd stat fstat lstat fstatat openat mkdirat unlinkat".split())
    with tempfile.TemporaryDirectory(prefix="minios-sdk-") as build:
        libraries = {arch: exports(Path(build), arch, declarations) for arch in arches}
        if args.check_network:
            check_network_switch(Path(build), arches, declarations, libraries)
        if args.check_named_memory:
            check_named_memory_switch(Path(build), arches, declarations, libraries)
    required.update(NETWORK_FUNCTIONS)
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
    if args.group_missing:
        report_headers(libraries, headers)
    if failed or (args.strict and any(names != reference for names in libraries.values())):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
