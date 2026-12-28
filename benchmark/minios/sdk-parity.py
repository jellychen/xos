"""Compare native SDK exports against the AArch64 library without assuming POSIX compliance."""

import argparse
from hashlib import sha256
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
WIDE_IO_FUNCTIONS = set((
    "fwide fgetwc getwc getwchar fputwc putwc putwchar fgetws fputws ungetwc"
).split())
C_THREAD_FUNCTIONS = set((
    "thrd_create thrd_current thrd_equal thrd_detach thrd_exit thrd_join thrd_sleep thrd_yield "
    "call_once mtx_init mtx_destroy mtx_lock mtx_unlock mtx_trylock mtx_timedlock "
    "cnd_init cnd_destroy cnd_signal cnd_broadcast cnd_wait cnd_timedwait "
    "tss_create tss_delete tss_get tss_set timespec_get"
).split())
MEMORY_STREAM_FUNCTIONS = {"fmemopen", "open_memstream"}
SHARED_STREAM_FUNCTIONS = {"open_wmemstream"}
BYTE_STREAM_FUNCTIONS = set((
    "fopen fdopen fclose freopen fflush fileno flockfile ftrylockfile funlockfile "
    "setvbuf setbuf feof ferror clearerr fseeko fseek ftello ftell "
    "fgetpos fsetpos rewind getc_unlocked fgetc getc getchar getchar_unlocked ungetc "
    "putc_unlocked fputc putc putchar putchar_unlocked fread fwrite fgets fputs "
    "puts getdelim getline printf vprintf fprintf vfprintf dprintf vdprintf "
    "snprintf vsnprintf sprintf vsprintf asprintf vasprintf scanf vscanf fscanf vfscanf sscanf vsscanf"
).split())
LOCALE_FUNCTIONS = set((
    "duplocale freelocale getlocalename_l isalnum_l isalpha_l isblank_l iscntrl_l isdigit_l "
    "isgraph_l islower_l isprint_l ispunct_l isspace_l isupper_l isxdigit_l localeconv "
    "newlocale setlocale strcasecmp_l strcoll_l strerror_l strncasecmp_l strxfrm_l tolower_l "
    "toupper_l uselocale"
).split())
LANGINFO_FUNCTIONS = set((
    "nl_langinfo nl_langinfo_l"
).split())
MULTIBYTE_FUNCTIONS = set((
    "btowc c16rtomb c32rtomb mblen mbrlen mbrtoc16 mbrtoc32 mbrtowc mbsinit mbsnrtowcs "
    "mbsrtowcs mbstowcs mbtowc wcrtomb wcsnrtombs wcsrtombs wcstombs wctob wctomb"
).split())
WIDE_FUNCTIONS = set((
    "iswalnum iswalpha iswblank iswcntrl iswctype iswdigit iswgraph iswlower iswprint iswpunct "
    "iswspace iswupper iswxdigit towctrans towlower towupper wcpcpy wcpncpy wcscasecmp wcscat "
    "wcschr wcscmp wcscoll wcscpy wcscspn wcsdup wcslcat wcslcpy wcslen wcsncasecmp wcsncat "
    "wcsncmp wcsncpy wcsnlen wcspbrk wcsrchr wcsspn wcsstr wcstok wcstol wcstoll wcstoul "
    "wcstoull wcswidth wcsxfrm wctrans wctype wcwidth wmemchr wmemcmp wmemcpy wmemmove wmemset"
).split())
WIDE_LOCALE_FUNCTIONS = set((
    "iswalnum_l iswalpha_l iswblank_l iswcntrl_l iswctype_l iswdigit_l iswgraph_l iswlower_l "
    "iswprint_l iswpunct_l iswspace_l iswupper_l iswxdigit_l towctrans_l towlower_l towupper_l "
    "wcscasecmp_l wcscoll_l wcsncasecmp_l wcsxfrm_l wctrans_l wctype_l"
).split())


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


def check_stream_headers(build, arch, config, expected):
    """Check stream identifiers with the actual compiler flags for this profile."""
    compiler = make(f"ARCH={arch}", f"BUILD={build}", f"MODULE_CONFIG={config}",
                    "sdk-compiler", capture=True).splitlines()
    scope = (BYTE_STREAM_FUNCTIONS | WIDE_IO_FUNCTIONS | MEMORY_STREAM_FUNCTIONS |
             SHARED_STREAM_FUNCTIONS | {"rename", "renameat"})
    source = "#include <stdio.h>\n#include <wchar.h>\n"
    for language, edition in (("c", "c17"), ("c++", "c++20")):
        flags = [*compiler, "-ffreestanding", "-Werror", "-D_POSIX_C_SOURCE=202405L",
                 "-I", str(MINIOS / "user/include"), "-x", language, "-std=" + edition]
        text = subprocess.check_output([*flags, "-E", "-P", "-dD", "-"], cwd=MINIOS,
                                       text=True, input=source)
        visible = set(re.findall(r"\b(\w+)\s*\(", text)) & scope
        if visible != expected & scope:
            raise AssertionError((arch, edition, "stream declarations",
                                  sorted(visible ^ (expected & scope))))
        macros = set(re.findall(r"^#define (stdin|stdout|stderr)\b", text, re.MULTILINE))
        if macros != ({"stdin", "stdout", "stderr"} if "fopen" in expected else set()):
            raise AssertionError((arch, edition, "standard streams", sorted(macros)))


def check_thread_headers(build, arch, config, expected):
    """Verify declarations, macros and compiler TLS selection for each pruned profile."""
    compiler = make(f"ARCH={arch}", f"BUILD={build}", f"MODULE_CONFIG={config}",
                    "sdk-compiler", capture=True).splitlines()
    threads = "thrd_create" in expected
    if ("-femulated-tls" in compiler) != threads:
        raise AssertionError((arch, "TLS compiler flags", threads))
    scope = C_THREAD_FUNCTIONS | {"abort"}
    source = "#include <threads.h>\n#include <stdlib.h>\n#include <assert.h>\n"
    for language, edition in (("c", "c17"), ("c++", "c++20")):
        flags = [*compiler, "-ffreestanding", "-Werror", "-D_POSIX_C_SOURCE=202405L",
                 "-I", str(MINIOS / "user/include"), "-x", language, "-std=" + edition]
        text = subprocess.check_output([*flags, "-E", "-P", "-dD", "-"], cwd=MINIOS,
                                       text=True, input=source)
        visible = set(re.findall(r"\b(\w+)\s*\(", text)) & scope
        if visible != expected & scope:
            raise AssertionError((arch, edition, "thread declarations",
                                  sorted(visible ^ (expected & scope))))
        macros = set(re.findall(r"^#define (\w+)", text, re.MULTILINE))
        wanted = {"ONCE_FLAG_INIT", "TIME_UTC", "TSS_DTOR_ITERATIONS"} if threads else set()
        if threads and language == "c":
            wanted.add("thread_local")
        if "abort" in expected:
            wanted.add("assert")
        actual = macros & {"thread_local", "ONCE_FLAG_INIT", "TSS_DTOR_ITERATIONS",
                           "TIME_UTC", "assert"}
        if actual != wanted:
            raise AssertionError((arch, edition, "thread macros", sorted(actual ^ wanted)))
        if ("__STDC_NO_THREADS__" in macros) == threads:
            raise AssertionError((arch, edition, "C thread availability", threads))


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
            if option in {"c_threads", "assertions"}:
                check_thread_headers(build, arch, config, expected)
            if option in {"stdio", "wide_io", "memstream"}:
                check_stream_headers(build, arch, config, expected)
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


def check_integer_formats(directory):
    """Ask each target's format checker about every byte, pointer and maximum-width type."""
    probe = directory / "integer-formats.probe"
    lines = ["#include <inttypes.h>",
             "void output(const char*, ...) __attribute__((format(printf, 1, 2)));",
             "void input(const char*, ...) __attribute__((format(scanf, 1, 2)));",
             "void formats(void) {"]
    variants = [(group + str(width), ("_" + group.lower() if group else "") + str(width))
                for group in ("", "LEAST", "FAST") for width in (8, 16, 32, 64)]
    for suffix, kind in variants + [("PTR", "ptr"), ("MAX", "max")]:
        for code in "diouxX":
            name = ("int" if code in "di" else "uint") + kind + "_t"
            lines.append(f'output("%" PRI{code}{suffix}, ({name})0);')
            if code != "X":
                lines.append(f'input("%" SCN{code}{suffix}, ({name}*)0);')
    probe.write_text("\n".join(lines + ["}"]) + "\n")
    return probe


def header_scope(directory, missing):
    """Read whole-header margin codes only, excluding optional content inside base headers."""
    groups = {}
    for name in sorted(missing):
        page = directory / (name.replace("/", "_") + ".html")
        content = page.read_bytes()
        source = content.decode("utf-8")
        section = re.search(r"SYNOPSIS</h4>(.*?)DESCRIPTION</h4>", source, re.DOTALL)
        if "The Open Group Base Specifications Issue 8" not in source or not section:
            raise ValueError(f"not an Issue 8 header page: {page}")
        synopsis = section[1]
        include = f"&lt;{name}&gt;"
        if "#include" not in synopsis or synopsis.count(include) != 1:
            raise ValueError(f"review include spelling in {page}")
        codes = re.findall(r"open_code\('(\w+)'\)", synopsis)
        if not codes and "opt-start.gif" not in synopsis and "opt-end.gif" not in synopsis:
            group = "base"
        elif (codes in (["XSI"], ["DC"]) and synopsis.count("opt-start.gif") == 1 and
              synopsis.count("opt-end.gif") == 1 and
              synopsis.index("opt-start.gif") < synopsis.index("#include") <
              synopsis.index(include) < synopsis.index("opt-end.gif")):
            group = codes[0]
        else:
            raise ValueError(f"unreviewed whole-header condition in {page}")
        groups.setdefault(group, set()).add(name)
        print("Issue 8 synopsis", name, group, sha256(content).hexdigest())
    for group, names in sorted(groups.items()):
        print(f"Unavailable {group} headers ({len(names)}):", *sorted(names))
    return groups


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
    formats = check_integer_formats(directory)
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
            subprocess.run([*flags, "-Wformat", "-fsyntax-only", formats, *(probes[name] for name in sorted(owned))],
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
    return set().union(*(index - found | dict(incomplete).keys() for found, incomplete in reports))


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
    parser.add_argument("--check-c-threads", action="store_true",
                        help="Check C thread, time, assertion and TLS switches and restoration")
    parser.add_argument("--check-streams", action="store_true",
                        help="Verify byte, wide and memory stream declarations, exports and restoration")
    parser.add_argument("--check-locale", action="store_true",
                        help="Remove and restore locale, codesets and wide character support")
    parser.add_argument("--check-numbers", action="store_true",
                        help="Remove and restore integer arithmetic, inttypes and scanf independently")
    parser.add_argument("--check-identity", action="store_true",
                        help="Independently remove and restore identity, libgen and endian interfaces")
    parser.add_argument("--check-select", action="store_true",
                        help="Verify select and pselect can be removed without losing poll or ppoll")
    parser.add_argument("--strict", action="store_true", help="Require identical symbol sets")
    parser.add_argument("--list-missing", action="store_true", help="Print missing names")
    parser.add_argument("--group-missing", action="store_true",
                        help="Group missing AArch64 exports by target set and public header")
    parser.add_argument("--header-index", type=Path, help="Local POSIX.1-2024 idx/head.html")
    parser.add_argument("--header-pages", type=Path,
                        help="Local basedefs directory with Issue 8 pages for all unavailable paths")
    parser.add_argument("--require-header-scope", action="append", choices=("base", "XSI", "DC"),
                        help="Require base header paths plus each selected whole-header option")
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
    if args.header_pages and not args.header_index:
        parser.error("--header-pages needs --header-index")
    if args.require_header_scope and not args.header_pages:
        parser.error("--require-header-scope needs --header-index and --header-pages")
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
                   "basename dirname uname gethostname be16toh be32toh be64toh le16toh le32toh le64toh "
                   "htobe16 htobe32 htobe64 htole16 htole32 htole64 "
                   "sched_yield _exit mkdir rmdir fsync mount umount umount2 "
                   "creat pread pwrite fdatasync getppid truncate ftruncate readv writev "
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
                   "abs labs llabs div ldiv lldiv imaxabs imaxdiv strtoimax strtoumax wcstoimax wcstoumax "
                   "strtol strtoul strtoll strtoull atoi atol atoll "
                   "mq_open mq_close mq_unlink mq_getattr mq_setattr mq_send mq_receive mq_timedsend mq_timedreceive mq_notify "
                   "symlink symlinkat readlink readlinkat "
                   "rename renameat chdir fchdir getcwd stat fstat lstat fstatat openat mkdirat unlinkat".split())
    with tempfile.TemporaryDirectory(prefix="minios-sdk-") as build:
        unavailable = check_headers(Path(build), arches, indexed_headers, headers) if indexed_headers else set()
        groups = header_scope(args.header_pages, unavailable) if args.header_pages else {}
        scope = {"base", *args.require_header_scope} if args.require_header_scope else set()
        libraries = {arch: exports(Path(build), arch, declarations) for arch in arches}
        if args.check_c_threads:
            for option, removed in (("c_threads", C_THREAD_FUNCTIONS), ("assertions", {"abort"})):
                check_io_switch(Path(build), arches, declarations, libraries, option, removed)
        if args.check_streams:
            streams = WIDE_IO_FUNCTIONS | MEMORY_STREAM_FUNCTIONS | SHARED_STREAM_FUNCTIONS
            for option, removed in (
                    ("wide_io", WIDE_IO_FUNCTIONS | SHARED_STREAM_FUNCTIONS),
                    ("memstream", MEMORY_STREAM_FUNCTIONS | SHARED_STREAM_FUNCTIONS),
                    ("stdio", BYTE_STREAM_FUNCTIONS | streams)):
                check_io_switch(Path(build), arches, declarations, libraries, option, removed)
        if args.check_locale:
            for option, removed in (
                    ("locale", LOCALE_FUNCTIONS | LANGINFO_FUNCTIONS | WIDE_LOCALE_FUNCTIONS),
                    ("langinfo", LANGINFO_FUNCTIONS),
                    ("multibyte", MULTIBYTE_FUNCTIONS),
                    ("utf8", set()),
                    ("wide", WIDE_FUNCTIONS | WIDE_LOCALE_FUNCTIONS)):
                check_io_switch(Path(build), arches, declarations, libraries, option, removed)
        if args.check_numbers:
            for option, removed in (
                    ("inttypes", {"imaxabs", "imaxdiv", "strtoimax", "strtoumax", "wcstoimax", "wcstoumax"}),
                    ("arithmetic", {"abs", "labs", "llabs", "div", "ldiv", "lldiv"}),
                    ("float_input", set()),
                    ("scanf", {"scanf", "vscanf", "fscanf", "vfscanf", "sscanf", "vsscanf"})):
                check_io_switch(Path(build), arches, declarations, libraries, option, removed)
        if args.check_identity:
            for option, removed in (
                    ("identity", {"uname", "gethostname"}),
                    ("libgen", {"basename", "dirname"}),
                    ("endian", {pattern.format(width) for width in (16, 32, 64)
                                for pattern in ("htobe{}", "htole{}", "be{}toh", "le{}toh")})):
                check_io_switch(Path(build), arches, declarations, libraries, option, removed)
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
    required.update(BYTE_STREAM_FUNCTIONS | WIDE_IO_FUNCTIONS | MEMORY_STREAM_FUNCTIONS |
                    SHARED_STREAM_FUNCTIONS)
    required.update(C_THREAD_FUNCTIONS | {"abort"})
    required.update(NETWORK_FUNCTIONS)
    required.update(LOCALE_FUNCTIONS | LANGINFO_FUNCTIONS | MULTIBYTE_FUNCTIONS |
                    WIDE_FUNCTIONS | WIDE_LOCALE_FUNCTIONS)
    reference = libraries["arm64"]
    failed = bool((args.require_headers and unavailable) or scope.intersection(groups))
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
