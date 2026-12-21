"""Compare native SDK exports against the AArch64 library without assuming POSIX compliance."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from smoke import MINIOS, make


LOCAL_FUNCTIONS = set((
    "socket socketpair accept accept4 bind connect listen recv recvfrom recvmsg "
    "send sendto sendmsg shutdown getsockname getpeername getsockopt setsockopt"
).split())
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
            if not LOCAL_FUNCTIONS <= names:
                raise AssertionError((arch, "local transport", sorted(LOCAL_FUNCTIONS - names)))
            expected = baseline[arch] if enabled else baseline[arch] - NETWORK_FUNCTIONS - {"minios_sendfileto"}
            if names != expected:
                raise AssertionError((arch, "network switch", sorted(names ^ expected)))
            print(arch, "network on" if enabled else "network off", "PASS")


def check_io_switch(build, arches, declarations, baseline, option, removed):
    """Verify exact symbol removal and restoration across repeated builds in the same tree."""
    config = build / f"{option}.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    disabled, count = re.subn(rf"(\b{option}\s*=\s*)true", r"\1false", template)
    if count != 1:
        raise ValueError(f"expected one {option} option")
    label = option.replace("_", " ")
    for enabled in (False, True):
        config.write_text(template if enabled else disabled)
        for arch in arches:
            names = exports(build, arch, declarations, config)
            # The Internet transport on arm64 still supplies the shared entry points.
            hidden = {"socketpair"} if arch == "arm64" and option == "local_sockets" else removed
            expected = baseline[arch] if enabled else baseline[arch] - hidden
            if names != expected:
                raise AssertionError((arch, label, sorted(names ^ expected)))
            print(arch, label, "on" if enabled else "off", "PASS")


def function_index(path):
    """Read the Issue 8 names with parentheses, including optional groups and macros."""
    source = path.read_text(encoding="utf-8")
    names = re.findall(r'<li><a href="\.\./functions/[^"]+"[^>]*><i>(\w+)</i>\(\)</a>', source)
    if len(names) != 1227 or len(set(names)) != len(names) or "<i>1243 Interfaces</i>" not in source:
        raise ValueError("unexpected Issue 8 function index, verify source and edition")
    return set(names)


def header_index(path):
    """Recognize the complete Issue 8 list before generating any include directives."""
    source = path.read_text(encoding="utf-8")
    names = re.findall(r'<li><a href="\.\./basedefs/[^"]+\.h\.html"[^>]*>&lt;'
                       r'([a-z][a-z0-9_]*(?:/[a-z][a-z0-9_]*)*\.h)&gt;</a>', source)
    if (len(names) != 86 or len(set(names)) != len(names) or
            source.count(".h.html") != len(names) or "<title>Headers</title>" not in source):
        raise ValueError("unexpected Issue 8 header index, verify source and edition")
    return set(names)


def check_headers(build, arches, index, headers):
    """Check standalone and repeated includes with each freestanding target compiler."""
    owned = index & headers.keys()
    print(f"Project header paths: {len(owned)}/{len(index)}", *sorted(owned))
    directory = build / "headers"
    directory.mkdir()
    probes = {}
    for name in sorted(index):
        file = directory / (name.replace("/", "-") + ".probe")
        file.write_text(f"#include <{name}>\n" * 2)
        probes[name] = file
    query = "".join(f'#if __has_include(<{name}>)\n"{name}"\n#endif\n'
                    for name in sorted(index))
    reports = {}
    for arch in arches:
        compiler = make(f"ARCH={arch}", f"BUILD={build}", "sdk-compiler", capture=True).splitlines()
        for language, edition in (("c", "c17"), ("c++", "c++20")):
            flags = [*compiler, "-ffreestanding", "-Werror", "-D_POSIX_C_SOURCE=202405L",
                     "-I", str(MINIOS / "user/include"), "-x", language, "-std=" + edition]
            output = subprocess.check_output([*flags, "-E", "-P", "-"], cwd=MINIOS,
                                             text=True, input=query)
            found = set(re.findall(r'^"([^"]+)"$', output, re.MULTILINE))
            if not owned <= found <= index:
                raise AssertionError((arch, edition, "header lookup", sorted(owned - found)))
            # Each input is a separate translation unit. A previous header cannot
            # supply a missing type or macro to the next one.
            subprocess.run([*flags, "-fsyntax-only", *(probes[name] for name in sorted(owned))],
                           cwd=MINIOS, check=True)
            # Some target compilers ship wrappers that depend on a separate C library.
            # A successful include lookup alone must never count them as available.
            incomplete = {}
            for name in sorted(found - owned):
                result = subprocess.run([*flags, "-fsyntax-only", probes[name]],
                                        cwd=MINIOS, stderr=subprocess.PIPE, text=True)
                if result.returncode:
                    problem = re.search(r"fatal error: '([^']+)' file not found", result.stderr)
                    if not problem or result.returncode != 1:
                        raise RuntimeError(result.stderr)
                    incomplete[name] = problem[1]
            usable = found - incomplete.keys()
            print(f"{arch} {edition}: {len(usable)}/{len(index)} header probes PASS "
                  f"(project={len(owned)} compiler={len(usable - owned)} "
                  f"incomplete={len(incomplete)} absent={len(index - found)})")
            key = (frozenset(found), tuple(incomplete.items()))
            reports.setdefault(key, []).append(f"{arch}/{edition}")
    for (found, incomplete), targets in reports.items():
        print("Header targets:", *targets)
        print("Compiler-provided paths:", *sorted(found - owned - dict(incomplete).keys()))
        print("Incomplete wrappers:", *(f"{name} needs {dependency}" for name, dependency in incomplete))
        print("Missing header paths:", *sorted(index - found))
    return all(found == index and not incomplete for found, incomplete in reports)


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
    parser.add_argument("--check-named-semaphore", action="store_true",
                        help="Verify independent removal and restoration of named semaphores")
    parser.add_argument("--check-pty", action="store_true",
                        help="Verify terminal APIs with pseudoterminals removed and restored")
    parser.add_argument("--check-local-sockets", action="store_true",
                        help="Verify independent removal and restoration of local sockets")
    parser.add_argument("--check-mqueue", action="store_true",
                        help="Verify independent removal and restoration of message queues")
    parser.add_argument("--check-symlinks", action="store_true",
                        help="Verify independent removal and restoration of symbolic links")
    parser.add_argument("--check-select", action="store_true",
                        help="Verify select and pselect can be removed without losing poll or ppoll")
    parser.add_argument("--strict", action="store_true", help="Require identical symbol sets")
    parser.add_argument("--list-missing", action="store_true", help="Print missing names")
    parser.add_argument("--group-missing", action="store_true",
                        help="Group missing AArch64 exports by target set and public header")
    parser.add_argument("--header-index", type=Path, help="Local POSIX.1-2024 idx/head.html")
    parser.add_argument("--require-headers", action="store_true",
                        help="Fail on unavailable header paths, including optional entries")
    parser.add_argument("--index", type=Path, help="Local POSIX.1-2024 idx/functions.html")
    parser.add_argument("--require-index", action="store_true",
                        help="Fail on unmatched index names, including optional entries")
    args = parser.parse_args()
    if args.require_index and not args.index:
        parser.error("--require-index needs --index")
    if args.require_headers and not args.header_index:
        parser.error("--require-headers needs --header-index")
    indexed_headers = header_index(args.header_index) if args.header_index else set()
    standard = function_index(args.index) if args.index else set()
    root = MINIOS / "user/include"
    headers = {}
    for header in sorted(root.rglob("*.h")):
        text = re.sub(r"/\*.*?\*/", "", header.read_text(), flags=re.DOTALL)
        headers[str(header.relative_to(root))] = set(re.findall(r"\b(\w+)\s*\(", text))
    declarations = set().union(*headers.values())
    arches = make("list-archs", capture=True).split()
    required = set("open fcntl close dup dup2 read write lseek unlink poll ppoll select pselect fork _Fork pthread_atfork waitpid getpid "
                   "nice getpriority setpriority getrlimit setrlimit prlimit "
                   "sched_yield _exit mkdir rmdir fsync mount umount umount2 "
                   "creat pread pwrite fdatasync getppid truncate ftruncate readv writev "
                   "fopen fdopen fclose freopen fflush fileno flockfile ftrylockfile funlockfile "
                   "setvbuf setbuf feof ferror clearerr fseeko fseek ftello ftell "
                   "fgetpos fsetpos rewind getc_unlocked fgetc getc getchar getchar_unlocked ungetc "
                   "putc_unlocked fputc putc putchar putchar_unlocked fread fwrite fgets fputs "
                   "puts getdelim getline "
                   "printf vprintf fprintf vfprintf dprintf vdprintf snprintf vsnprintf sprintf vsprintf asprintf vasprintf "
                   "fnmatch glob globfree opendir fdopendir readdir readdir_r dirfd closedir rewinddir seekdir telldir "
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
                   "getpgid getpgrp setpgid getsid setsid wait "
                   "sigaction signal sigaltstack sigsuspend pause "
                   "posix_spawnattr_setsigdefault posix_spawnattr_getsigdefault "
                   "kill pthread_kill raise sigqueue sigpending sigwait sigwaitinfo sigtimedwait "
                   "sigemptyset sigfillset sigaddset sigdelset sigismember sigprocmask pthread_sigmask "
                   "posix_spawnattr_setsigmask posix_spawnattr_getsigmask "
                   "clock_gettime clock_getres nanosleep clock_nanosleep "
                   "sem_open sem_close sem_unlink sem_init sem_destroy sem_getvalue sem_post sem_wait sem_trywait "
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
                   "isatty ttyname ttyname_r tcgetpgrp tcsetpgrp ioctl "
                   "tcgetsid tcdrain tcflow tcflush tcgetattr tcsetattr tcgetwinsize tcsetwinsize "
                   "cfgetispeed cfgetospeed cfsetispeed cfsetospeed "
                   "posix_openpt grantpt unlockpt ptsname ptsname_r "
                   "getenv setenv putenv unsetenv clearenv mmap mprotect munmap mlock munlock msync "
                   "shm_open shm_unlink "
                   "strxfrm "
                   "isupper islower isalpha isdigit isalnum isblank isspace "
                   "iscntrl isgraph isprint ispunct isxdigit tolower toupper "
                   "strtol strtoul strtoll strtoull atoi atol atoll "
                   "mq_open mq_close mq_unlink mq_getattr mq_setattr mq_send mq_receive mq_timedsend mq_timedreceive mq_notify "
                   "symlink symlinkat readlink readlinkat "
                   "rename renameat chdir fchdir getcwd stat fstat lstat fstatat openat mkdirat unlinkat".split())
    with tempfile.TemporaryDirectory(prefix="minios-sdk-") as build:
        complete_headers = not indexed_headers or check_headers(Path(build), arches, indexed_headers, headers)
        libraries = {arch: exports(Path(build), arch, declarations) for arch in arches}
        if args.check_network:
            check_network_switch(Path(build), arches, declarations, libraries)
        if args.check_named_memory:
            check_io_switch(Path(build), arches, declarations, libraries,
                            "named_memory", {"shm_open", "shm_unlink"})
        if args.check_named_semaphore:
            check_io_switch(Path(build), arches, declarations, libraries,
                            "named_semaphore", {"sem_open", "sem_close", "sem_unlink"})
        if args.check_pty:
            check_io_switch(Path(build), arches, declarations, libraries,
                            "pty", {"posix_openpt", "grantpt", "unlockpt", "ptsname", "ptsname_r"})
        if args.check_local_sockets:
            check_io_switch(Path(build), arches, declarations, libraries,
                            "local_sockets", LOCAL_FUNCTIONS)
        if args.check_mqueue:
            check_io_switch(Path(build), arches, declarations, libraries, "mqueue",
                            {"mq_open", "mq_close", "mq_unlink", "mq_getattr", "mq_setattr", "mq_send", "mq_receive", "mq_timedsend", "mq_timedreceive", "mq_notify"})
        if args.check_symlinks:
            check_io_switch(Path(build), arches, declarations, libraries, "symlinks",
                            {"symlink", "symlinkat", "readlink", "readlinkat"})
        if args.check_select:
            check_io_switch(Path(build), arches, declarations, libraries,
                            "select", {"select", "pselect"})
    required.update(LOCAL_FUNCTIONS)
    required.update(NETWORK_FUNCTIONS)
    reference = libraries["arm64"]
    failed = args.require_headers and not complete_headers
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
        if standard:
            shared = set.intersection(*libraries.values())
            gap = (reference - shared) & standard
            print(f"Indexed names in the architecture gap ({len(gap)}):", " ".join(sorted(gap)))
    if failed or (args.strict and any(names != reference for names in libraries.values())):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
