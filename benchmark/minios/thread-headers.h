/**
 * @file thread-headers.h
 * @brief C17 compile checks for native synchronization limits and signatures.
 */

#ifndef MINIOS_BENCHMARK_THREAD_HEADERS_H
#define MINIOS_BENCHMARK_THREAD_HEADERS_H

#include "user/include/termios.h"

/*
 * Include termios on its own. The native byte indices are distinct and
 * ordered in the wire layout, including the two optional shared slots.
 */
#if !(                                                                                   \
    VINTR < VQUIT && VQUIT < VERASE && VERASE < VKILL && VKILL < VEOF && VEOF < VTIME && \
    VTIME < VMIN && VMIN < VSTART && VSTART < VSTOP && VSTOP < VSUSP && VSUSP < VEOL &&  \
    VEOL < NCCS)
#error Unexpected native control character indices
#endif

_Static_assert(
    sizeof(cc_t) <= sizeof(long) && sizeof(speed_t) <= sizeof(long) &&
        sizeof(tcflag_t) <= sizeof(long),
    "terminal integer widths");
_Static_assert(_Generic(tcgetsid(0), pid_t: 1, default: 0), "session type");
_Static_assert(_Generic(((struct termios*)0)->c_cc[0], cc_t: 1, default: 0), "control bytes");
_Static_assert(_Generic(((struct termios*)0)->c_cflag, tcflag_t: 1, default: 0), "control flags");

#include "user/include/endian.h"
#include "user/include/inttypes.h"
#include "user/include/libgen.h"
#include "user/include/sys/utsname.h"
#include "user/include/limits.h"

_Static_assert(SEM_VALUE_MAX >= _POSIX_SEM_VALUE_MAX, "semaphore range");
_Static_assert(PTHREAD_KEYS_MAX >= _POSIX_THREAD_KEYS_MAX, "thread keys");
_Static_assert(PTHREAD_DESTRUCTOR_ITERATIONS >= _POSIX_THREAD_DESTRUCTOR_ITERATIONS, "destructors");
_Static_assert(IOV_MAX >= _XOPEN_IOV_MAX, "vector capacity");
_Static_assert(SSIZE_MAX >= _POSIX_SSIZE_MAX, "transfer size");
_Static_assert(CHAR_MIN == ((char)-1 < 0 ? SCHAR_MIN : 0), "plain char signedness");
_Static_assert(CHAR_BIT == 8 && UCHAR_MAX == (unsigned char)-1, "byte range");
_Static_assert(USHRT_MAX == (unsigned short)-1 && UINT_MAX == (unsigned)-1, "integer range");
_Static_assert(
    ULONG_MAX == (unsigned long)-1 && ULLONG_MAX == (unsigned long long)-1,
    "wide integer range");

#include "user/include/arpa/inet.h"
#include "user/include/fnmatch.h"
#include "user/include/glob.h"
#include "user/include/mqueue.h"
#include "user/include/netdb.h"
#include "user/include/assert.h"
#include "user/include/threads.h"
#include "user/include/pthread.h"
#include "user/include/poll.h"
#include "user/include/semaphore.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/select.h"
#include "user/include/sys/un.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/ioctl.h"
#include "user/include/ctype.h"
#include "user/include/langinfo.h"
#include "user/include/locale.h"
#include "user/include/strings.h"
#include "user/include/uchar.h"
#include "user/include/wchar.h"
#include "user/include/wctype.h"
#include "user/include/unistd.h"

_Static_assert(sizeof(sem_t) == 8, "native semaphore storage");
_Static_assert((ssize_t)SSIZE_MAX > 0 && (size_t)SSIZE_MAX == (size_t)-1 / 2, "ssize_t range");

#define MINIOS_SIGNATURE(function, type) \
    _Static_assert(_Generic(&(function), type: 1, default: 0), #function)

_Static_assert(sizeof(wint_t) <= sizeof(long), "wide character promotion");
_Static_assert(WCHAR_MAX >= 0x10ffff && WCHAR_MIN <= 0, "wide character range");
#if MINIOS_MODULE_utf8
_Static_assert(MB_LEN_MAX == 4, "UTF-8 upper bound");
#else
_Static_assert(MB_LEN_MAX == 1, "single-byte upper bound");
#endif

#if MINIOS_MODULE_c_threads == defined(__STDC_NO_THREADS__)
#error C thread availability must be known before including the SDK headers
#endif
#if MINIOS_MODULE_c_threads
#if defined(MINIOS_C_THREAD_PROBE)
/**
 * @brief Resolves the actual C17 spelling in a translation unit separate from its C++ caller.
 * @return The calling thread's initialized integer.
 */
int* MiniOSCThreadCell(void) {
    static thread_local int cell = 29;
    return &cell;
}
#endif

_Static_assert(TIME_UTC > 0 && PTHREAD_NULL == 0, "C thread constants");
_Static_assert(_Generic((thrd_t)0, pthread_t: 1, default: 0), "thread identity");
_Static_assert(_Generic((thrd_start_t)0, int (*)(void*): 1, default: 0), "C entry point");
_Static_assert(_Generic((tss_dtor_t)0, void (*)(void*): 1, default: 0), "C destructor");
#if TSS_DTOR_ITERATIONS != PTHREAD_DESTRUCTOR_ITERATIONS
#error "Inconsistent destructor iteration limits"
#endif
MINIOS_SIGNATURE(timespec_get, int (*)(struct timespec*, int));
MINIOS_SIGNATURE(thrd_create, int (*)(thrd_t*, thrd_start_t, void*));
MINIOS_SIGNATURE(thrd_current, thrd_t (*)(void));
MINIOS_SIGNATURE(thrd_equal, int (*)(thrd_t, thrd_t));
MINIOS_SIGNATURE(thrd_detach, int (*)(thrd_t));
MINIOS_SIGNATURE(thrd_exit, void (*)(int));
MINIOS_SIGNATURE(thrd_join, int (*)(thrd_t, int*));
MINIOS_SIGNATURE(thrd_sleep, int (*)(const struct timespec*, struct timespec*));
MINIOS_SIGNATURE(thrd_yield, void (*)(void));
MINIOS_SIGNATURE(call_once, void (*)(once_flag*, void (*)(void)));
MINIOS_SIGNATURE(mtx_init, int (*)(mtx_t*, int));
MINIOS_SIGNATURE(mtx_destroy, void (*)(mtx_t*));
MINIOS_SIGNATURE(mtx_lock, int (*)(mtx_t*));
MINIOS_SIGNATURE(mtx_unlock, int (*)(mtx_t*));
MINIOS_SIGNATURE(mtx_trylock, int (*)(mtx_t*));
MINIOS_SIGNATURE(mtx_timedlock, int (*)(mtx_t*, const struct timespec*));
MINIOS_SIGNATURE(cnd_init, int (*)(cnd_t*));
MINIOS_SIGNATURE(cnd_destroy, void (*)(cnd_t*));
MINIOS_SIGNATURE(cnd_signal, int (*)(cnd_t*));
MINIOS_SIGNATURE(cnd_broadcast, int (*)(cnd_t*));
MINIOS_SIGNATURE(cnd_wait, int (*)(cnd_t*, mtx_t*));
MINIOS_SIGNATURE(cnd_timedwait, int (*)(cnd_t*, mtx_t*, const struct timespec*));
MINIOS_SIGNATURE(tss_create, int (*)(tss_t*, tss_dtor_t));
MINIOS_SIGNATURE(tss_delete, void (*)(tss_t));
MINIOS_SIGNATURE(tss_get, void* (*)(tss_t));
MINIOS_SIGNATURE(tss_set, int (*)(tss_t, void*));
#endif

#if MINIOS_MODULE_assertions
MINIOS_SIGNATURE(abort, void (*)(void));
#endif

#if MINIOS_MODULE_locale
MINIOS_SIGNATURE(isupper_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(islower_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isalpha_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isdigit_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isalnum_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isblank_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isspace_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(iscntrl_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isgraph_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isprint_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(ispunct_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(isxdigit_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(tolower_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(toupper_l, int (*)(int, locale_t));
MINIOS_SIGNATURE(strncasecmp_l, int (*)(const char*, const char*, size_t, locale_t));
MINIOS_SIGNATURE(strcasecmp_l, int (*)(const char*, const char*, locale_t));
MINIOS_SIGNATURE(strcoll_l, int (*)(const char*, const char*, locale_t));
MINIOS_SIGNATURE(strxfrm_l, size_t (*)(char*, const char*, size_t, locale_t));
MINIOS_SIGNATURE(strerror_l, char* (*)(int, locale_t));
MINIOS_SIGNATURE(setlocale, char* (*)(int, const char*));
MINIOS_SIGNATURE(localeconv, struct lconv* (*)(void));
MINIOS_SIGNATURE(newlocale, locale_t (*)(int, const char*, locale_t));
MINIOS_SIGNATURE(duplocale, locale_t (*)(locale_t));
MINIOS_SIGNATURE(freelocale, void (*)(locale_t));
MINIOS_SIGNATURE(uselocale, locale_t (*)(locale_t));
MINIOS_SIGNATURE(getlocalename_l, const char* (*)(int, locale_t));
#endif

#if MINIOS_MODULE_langinfo
MINIOS_SIGNATURE(nl_langinfo, char* (*)(nl_item));
MINIOS_SIGNATURE(nl_langinfo_l, char* (*)(nl_item, locale_t));
#endif

#if MINIOS_MODULE_multibyte
MINIOS_SIGNATURE(c16rtomb, size_t (*)(char*, char16_t, mbstate_t*));
MINIOS_SIGNATURE(c32rtomb, size_t (*)(char*, char32_t, mbstate_t*));
MINIOS_SIGNATURE(mbrtoc16, size_t (*)(char16_t*, const char*, size_t, mbstate_t*));
MINIOS_SIGNATURE(mbrtoc32, size_t (*)(char32_t*, const char*, size_t, mbstate_t*));
MINIOS_SIGNATURE(mbsinit, int (*)(const mbstate_t*));
MINIOS_SIGNATURE(btowc, wint_t (*)(int));
MINIOS_SIGNATURE(wctob, int (*)(wint_t));
MINIOS_SIGNATURE(mbrlen, size_t (*)(const char*, size_t, mbstate_t*));
MINIOS_SIGNATURE(mbrtowc, size_t (*)(wchar_t*, const char*, size_t, mbstate_t*));
MINIOS_SIGNATURE(wcrtomb, size_t (*)(char*, wchar_t, mbstate_t*));
MINIOS_SIGNATURE(mbsrtowcs, size_t (*)(wchar_t*, const char**, size_t, mbstate_t*));
MINIOS_SIGNATURE(mbsnrtowcs, size_t (*)(wchar_t*, const char**, size_t, size_t, mbstate_t*));
MINIOS_SIGNATURE(wcsrtombs, size_t (*)(char*, const wchar_t**, size_t, mbstate_t*));
MINIOS_SIGNATURE(wcsnrtombs, size_t (*)(char*, const wchar_t**, size_t, size_t, mbstate_t*));
MINIOS_SIGNATURE(mblen, int (*)(const char*, size_t));
MINIOS_SIGNATURE(mbtowc, int (*)(wchar_t*, const char*, size_t));
MINIOS_SIGNATURE(wctomb, int (*)(char*, wchar_t));
MINIOS_SIGNATURE(mbstowcs, size_t (*)(wchar_t*, const char*, size_t));
MINIOS_SIGNATURE(wcstombs, size_t (*)(char*, const wchar_t*, size_t));
#endif

#if MINIOS_MODULE_wide
MINIOS_SIGNATURE(wmemcpy, wchar_t* (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wmemmove, wchar_t* (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wmemset, wchar_t* (*)(wchar_t*, wchar_t, size_t));
MINIOS_SIGNATURE(wmemchr, wchar_t* (*)(const wchar_t*, wchar_t, size_t));
MINIOS_SIGNATURE(wcslen, size_t (*)(const wchar_t*));
MINIOS_SIGNATURE(wcsnlen, size_t (*)(const wchar_t*, size_t));
MINIOS_SIGNATURE(wcscmp, int (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcsncmp, int (*)(const wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wmemcmp, int (*)(const wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcscasecmp, int (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcsncasecmp, int (*)(const wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcscoll, int (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcpcpy, wchar_t* (*)(wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcpncpy, wchar_t* (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcscpy, wchar_t* (*)(wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcsncpy, wchar_t* (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcscat, wchar_t* (*)(wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcsncat, wchar_t* (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcslcpy, size_t (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcslcat, size_t (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcsdup, wchar_t* (*)(const wchar_t*));
MINIOS_SIGNATURE(wcsxfrm, size_t (*)(wchar_t*, const wchar_t*, size_t));
MINIOS_SIGNATURE(wcschr, wchar_t* (*)(const wchar_t*, wchar_t));
MINIOS_SIGNATURE(wcsrchr, wchar_t* (*)(const wchar_t*, wchar_t));
MINIOS_SIGNATURE(wcsspn, size_t (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcscspn, size_t (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcspbrk, wchar_t* (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcsstr, wchar_t* (*)(const wchar_t*, const wchar_t*));
MINIOS_SIGNATURE(wcstok, wchar_t* (*)(wchar_t*, const wchar_t*, wchar_t**));
MINIOS_SIGNATURE(wcstol, long (*)(const wchar_t*, wchar_t**, int));
MINIOS_SIGNATURE(wcstoul, unsigned long (*)(const wchar_t*, wchar_t**, int));
MINIOS_SIGNATURE(wcstoll, long long (*)(const wchar_t*, wchar_t**, int));
MINIOS_SIGNATURE(wcstoull, unsigned long long (*)(const wchar_t*, wchar_t**, int));
MINIOS_SIGNATURE(wcwidth, int (*)(wchar_t));
MINIOS_SIGNATURE(wcswidth, int (*)(const wchar_t*, size_t));
MINIOS_SIGNATURE(iswalnum, int (*)(wint_t));
MINIOS_SIGNATURE(iswalpha, int (*)(wint_t));
MINIOS_SIGNATURE(iswblank, int (*)(wint_t));
MINIOS_SIGNATURE(iswcntrl, int (*)(wint_t));
MINIOS_SIGNATURE(iswdigit, int (*)(wint_t));
MINIOS_SIGNATURE(iswgraph, int (*)(wint_t));
MINIOS_SIGNATURE(iswlower, int (*)(wint_t));
MINIOS_SIGNATURE(iswprint, int (*)(wint_t));
MINIOS_SIGNATURE(iswpunct, int (*)(wint_t));
MINIOS_SIGNATURE(iswspace, int (*)(wint_t));
MINIOS_SIGNATURE(iswupper, int (*)(wint_t));
MINIOS_SIGNATURE(iswxdigit, int (*)(wint_t));
MINIOS_SIGNATURE(towlower, wint_t (*)(wint_t));
MINIOS_SIGNATURE(towupper, wint_t (*)(wint_t));
MINIOS_SIGNATURE(wctype, wctype_t (*)(const char*));
MINIOS_SIGNATURE(wctrans, wctrans_t (*)(const char*));
MINIOS_SIGNATURE(iswctype, int (*)(wint_t, wctype_t));
MINIOS_SIGNATURE(towctrans, wint_t (*)(wint_t, wctrans_t));
#endif

#if MINIOS_MODULE_wide && MINIOS_MODULE_locale
MINIOS_SIGNATURE(wcscasecmp_l, int (*)(const wchar_t*, const wchar_t*, locale_t));
MINIOS_SIGNATURE(wcsncasecmp_l, int (*)(const wchar_t*, const wchar_t*, size_t, locale_t));
MINIOS_SIGNATURE(wcscoll_l, int (*)(const wchar_t*, const wchar_t*, locale_t));
MINIOS_SIGNATURE(wcsxfrm_l, size_t (*)(wchar_t*, const wchar_t*, size_t, locale_t));
MINIOS_SIGNATURE(iswalnum_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswalpha_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswblank_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswcntrl_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswdigit_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswgraph_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswlower_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswprint_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswpunct_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswspace_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswupper_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(iswxdigit_l, int (*)(wint_t, locale_t));
MINIOS_SIGNATURE(towlower_l, wint_t (*)(wint_t, locale_t));
MINIOS_SIGNATURE(towupper_l, wint_t (*)(wint_t, locale_t));
MINIOS_SIGNATURE(wctype_l, wctype_t (*)(const char*, locale_t));
MINIOS_SIGNATURE(wctrans_l, wctrans_t (*)(const char*, locale_t));
MINIOS_SIGNATURE(iswctype_l, int (*)(wint_t, wctype_t, locale_t));
MINIOS_SIGNATURE(towctrans_l, wint_t (*)(wint_t, wctrans_t, locale_t));
#endif

#if MINIOS_MODULE_wide_io
MINIOS_SIGNATURE(fwide, int (*)(FILE*, int));
MINIOS_SIGNATURE(fgetwc, wint_t (*)(FILE*));
MINIOS_SIGNATURE(getwc, wint_t (*)(FILE*));
MINIOS_SIGNATURE(getwchar, wint_t (*)(void));
MINIOS_SIGNATURE(fputwc, wint_t (*)(wchar_t, FILE*));
MINIOS_SIGNATURE(putwc, wint_t (*)(wchar_t, FILE*));
MINIOS_SIGNATURE(putwchar, wint_t (*)(wchar_t));
MINIOS_SIGNATURE(fgetws, wchar_t* (*)(wchar_t*, int, FILE*));
MINIOS_SIGNATURE(fputws, int (*)(const wchar_t*, FILE*));
MINIOS_SIGNATURE(ungetwc, wint_t (*)(wint_t, FILE*));
#endif

#if MINIOS_MODULE_memstream
MINIOS_SIGNATURE(fmemopen, FILE* (*)(void*, size_t, const char*));
MINIOS_SIGNATURE(open_memstream, FILE* (*)(char**, size_t*));
#endif

#if MINIOS_MODULE_wide_io && MINIOS_MODULE_memstream
MINIOS_SIGNATURE(open_wmemstream, FILE* (*)(wchar_t**, size_t*));
#endif

#if MINIOS_MODULE_arithmetic
MINIOS_SIGNATURE(abs, int (*)(int));
MINIOS_SIGNATURE(labs, long (*)(long));
MINIOS_SIGNATURE(llabs, long long (*)(long long));
MINIOS_SIGNATURE(div, div_t (*)(int, int));
MINIOS_SIGNATURE(ldiv, ldiv_t (*)(long, long));
MINIOS_SIGNATURE(lldiv, lldiv_t (*)(long long, long long));
#endif

#if MINIOS_MODULE_inttypes
MINIOS_SIGNATURE(imaxabs, intmax_t (*)(intmax_t));
MINIOS_SIGNATURE(imaxdiv, imaxdiv_t (*)(intmax_t, intmax_t));
MINIOS_SIGNATURE(strtoimax, intmax_t (*)(const char*, char**, int));
MINIOS_SIGNATURE(strtoumax, uintmax_t (*)(const char*, char**, int));
MINIOS_SIGNATURE(wcstoimax, intmax_t (*)(const wchar_t*, wchar_t**, int));
MINIOS_SIGNATURE(wcstoumax, uintmax_t (*)(const wchar_t*, wchar_t**, int));
#endif

#if MINIOS_MODULE_scanf
MINIOS_SIGNATURE(scanf, int (*)(const char*, ...));
MINIOS_SIGNATURE(vscanf, int (*)(const char*, va_list));
MINIOS_SIGNATURE(fscanf, int (*)(FILE*, const char*, ...));
MINIOS_SIGNATURE(vfscanf, int (*)(FILE*, const char*, va_list));
MINIOS_SIGNATURE(sscanf, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(vsscanf, int (*)(const char*, const char*, va_list));
#endif

#if BIG_ENDIAN == LITTLE_ENDIAN || BYTE_ORDER != __BYTE_ORDER__ || \
    (BYTE_ORDER != BIG_ENDIAN && BYTE_ORDER != LITTLE_ENDIAN)
#error Unexpected native byte order
#endif

_Static_assert(HOST_NAME_MAX >= _POSIX_HOST_NAME_MAX && _POSIX_HOST_NAME_MAX == 255, "host names");
_Static_assert(_Generic(((struct utsname*)0)->machine[0], char: 1, default: 0), "machine field");
MINIOS_SIGNATURE(uname, int (*)(struct utsname*));
MINIOS_SIGNATURE(gethostname, int (*)(char*, size_t));
MINIOS_SIGNATURE(basename, char* (*)(char*));
MINIOS_SIGNATURE(dirname, char* (*)(char*));
MINIOS_SIGNATURE(htobe16, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(be16toh, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(htole16, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(le16toh, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(htobe32, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(be32toh, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(htole32, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(le32toh, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(htobe64, uint64_t (*)(uint64_t));
MINIOS_SIGNATURE(be64toh, uint64_t (*)(uint64_t));
MINIOS_SIGNATURE(htole64, uint64_t (*)(uint64_t));
MINIOS_SIGNATURE(le64toh, uint64_t (*)(uint64_t));

_Static_assert((rlim_t)-1 > 0 && sizeof(rlim_t) == 8, "unsigned native limits");
_Static_assert(sizeof(struct rlimit) == 2 * sizeof(rlim_t), "soft and hard pair");
_Static_assert(RLIM_SAVED_MAX == RLIM_INFINITY && RLIM_SAVED_CUR == RLIM_INFINITY, "saved bounds");
_Static_assert(
    NZERO == 20 && PRIO_PROCESS != PRIO_PGRP && PRIO_PGRP != PRIO_USER && PRIO_PROCESS != PRIO_USER,
    "priority range and selectors");
MINIOS_SIGNATURE(getrlimit, int (*)(int, struct rlimit*));
MINIOS_SIGNATURE(setrlimit, int (*)(int, const struct rlimit*));
MINIOS_SIGNATURE(prlimit, int (*)(pid_t, int, const struct rlimit*, struct rlimit*));
MINIOS_SIGNATURE(getpriority, int (*)(int, id_t));
MINIOS_SIGNATURE(setpriority, int (*)(int, id_t, int));
MINIOS_SIGNATURE(nice, int (*)(int));

_Static_assert((cc_t)-1 > 0 && (speed_t)-1 > 0 && (tcflag_t)-1 > 0, "unsigned terminal types");
_Static_assert(TTY_NAME_MAX >= _POSIX_TTY_NAME_MAX, "terminal names");
_Static_assert(sizeof(struct winsize) == 8 && sizeof(struct termios) == 36, "line control ABI");
_Static_assert(_Generic(((struct winsize*)0)->ws_row, unsigned short: 1, default: 0), "rows");
_Static_assert(_Generic(((struct winsize*)0)->ws_col, unsigned short: 1, default: 0), "columns");
_Static_assert(sizeof(((struct termios*)0)->c_cc) == NCCS * sizeof(cc_t), "control array");
_Static_assert((CS8 & CSIZE) == CS8 && (CS7 & CSIZE) == CS7 && CS7 != CS8, "character width");
MINIOS_SIGNATURE(isatty, int (*)(int));
MINIOS_SIGNATURE(ttyname, char* (*)(int));
MINIOS_SIGNATURE(ttyname_r, int (*)(int, char*, size_t));
MINIOS_SIGNATURE(tcgetpgrp, pid_t (*)(int));
MINIOS_SIGNATURE(tcsetpgrp, int (*)(int, pid_t));
MINIOS_SIGNATURE(tcgetsid, pid_t (*)(int));
MINIOS_SIGNATURE(tcdrain, int (*)(int));
MINIOS_SIGNATURE(tcflow, int (*)(int, int));
MINIOS_SIGNATURE(tcflush, int (*)(int, int));
MINIOS_SIGNATURE(tcgetattr, int (*)(int, struct termios*));
MINIOS_SIGNATURE(tcsetattr, int (*)(int, int, const struct termios*));
MINIOS_SIGNATURE(tcgetwinsize, int (*)(int, struct winsize*));
MINIOS_SIGNATURE(tcsetwinsize, int (*)(int, const struct winsize*));
MINIOS_SIGNATURE(cfgetispeed, speed_t (*)(const struct termios*));
MINIOS_SIGNATURE(cfgetospeed, speed_t (*)(const struct termios*));
MINIOS_SIGNATURE(cfsetispeed, int (*)(struct termios*, speed_t));
MINIOS_SIGNATURE(cfsetospeed, int (*)(struct termios*, speed_t));
MINIOS_SIGNATURE(ioctl, int (*)(int, unsigned long, ...));
#if MINIOS_MODULE_pty
MINIOS_SIGNATURE(posix_openpt, int (*)(int));
MINIOS_SIGNATURE(grantpt, int (*)(int));
MINIOS_SIGNATURE(unlockpt, int (*)(int));
MINIOS_SIGNATURE(ptsname, char* (*)(int));
MINIOS_SIGNATURE(ptsname_r, int (*)(int, char*, size_t));
#endif

_Static_assert(sizeof(struct sockaddr_storage) >= sizeof(struct sockaddr_un), "local storage");
_Static_assert(sizeof(struct sockaddr_storage) >= sizeof(struct sockaddr_in6), "IPv6 storage");
_Static_assert(
    _Alignof(struct sockaddr_storage) >= _Alignof(struct sockaddr_in6),
    "address alignment");
_Static_assert(
    offsetof(struct sockaddr_storage, ss_family) == offsetof(struct sockaddr, sa_family),
    "family offset");
_Static_assert(_Generic(((struct linger*)0)->l_linger, int: 1, default: 0), "linger interval");
_Static_assert(CMSG_SPACE(sizeof(int)) >= CMSG_LEN(sizeof(int)), "ancillary alignment");
_Static_assert(
    SOMAXCONN > 0 && !(SOCK_NONBLOCK & (SOCK_CLOEXEC | SOCK_CLOFORK)) &&
        !(SOCK_CLOEXEC & SOCK_CLOFORK),
    "disjoint creation flags");

#if MINIOS_MODULE_local_sockets
_Static_assert(_Generic(((struct msghdr*)0)->msg_iovlen, int: 1, default: 0), "vector count");
_Static_assert(
    _Generic(((struct msghdr*)0)->msg_controllen, socklen_t: 1, default: 0),
    "control length");
_Static_assert(_Generic(((struct cmsghdr*)0)->cmsg_len, socklen_t: 1, default: 0), "record length");
_Static_assert(sizeof(struct msghdr) == 7 * sizeof(void*), "native message layout");
_Static_assert(sizeof(struct cmsghdr) == sizeof(void*) + 2 * sizeof(int), "native control layout");
MINIOS_SIGNATURE(socket, int (*)(int, int, int));
MINIOS_SIGNATURE(socketpair, int (*)(int, int, int, int*));
MINIOS_SIGNATURE(bind, int (*)(int, const struct sockaddr*, socklen_t));
MINIOS_SIGNATURE(connect, int (*)(int, const struct sockaddr*, socklen_t));
MINIOS_SIGNATURE(listen, int (*)(int, int));
MINIOS_SIGNATURE(accept, int (*)(int, struct sockaddr*, socklen_t*));
MINIOS_SIGNATURE(accept4, int (*)(int, struct sockaddr*, socklen_t*, int));
MINIOS_SIGNATURE(send, ssize_t (*)(int, const void*, size_t, int));
MINIOS_SIGNATURE(recv, ssize_t (*)(int, void*, size_t, int));
MINIOS_SIGNATURE(
    sendto,
    ssize_t (*)(int, const void*, size_t, int, const struct sockaddr*, socklen_t));
MINIOS_SIGNATURE(recvfrom, ssize_t (*)(int, void*, size_t, int, struct sockaddr*, socklen_t*));
MINIOS_SIGNATURE(sendmsg, ssize_t (*)(int, const struct msghdr*, int));
MINIOS_SIGNATURE(recvmsg, ssize_t (*)(int, struct msghdr*, int));
MINIOS_SIGNATURE(setsockopt, int (*)(int, int, int, const void*, socklen_t));
MINIOS_SIGNATURE(getsockopt, int (*)(int, int, int, void*, socklen_t*));
MINIOS_SIGNATURE(getsockname, int (*)(int, struct sockaddr*, socklen_t*));
MINIOS_SIGNATURE(getpeername, int (*)(int, struct sockaddr*, socklen_t*));
MINIOS_SIGNATURE(shutdown, int (*)(int, int));
#endif

#if MINIOS_MODULE_mqueue
_Static_assert(_POSIX_MQ_OPEN_MAX == 8, "minimum queue descriptors");
_Static_assert(_POSIX_MQ_PRIO_MAX == 32 && MQ_PRIO_MAX >= _POSIX_MQ_PRIO_MAX, "queue priorities");
_Static_assert(sizeof(struct mq_attr) == 4 * sizeof(long), "queue attributes");
MINIOS_SIGNATURE(mq_open, mqd_t (*)(const char*, int, ...));
MINIOS_SIGNATURE(mq_close, int (*)(mqd_t));
MINIOS_SIGNATURE(mq_unlink, int (*)(const char*));
MINIOS_SIGNATURE(mq_notify, int (*)(mqd_t, const struct sigevent*));
MINIOS_SIGNATURE(mq_getattr, int (*)(mqd_t, struct mq_attr*));
MINIOS_SIGNATURE(mq_setattr, int (*)(mqd_t, const struct mq_attr*, struct mq_attr*));
MINIOS_SIGNATURE(mq_send, int (*)(mqd_t, const char*, size_t, unsigned));
MINIOS_SIGNATURE(mq_receive, ssize_t (*)(mqd_t, char*, size_t, unsigned*));
MINIOS_SIGNATURE(
    mq_timedsend,
    int (*)(mqd_t, const char*, size_t, unsigned, const struct timespec*));
MINIOS_SIGNATURE(
    mq_timedreceive,
    ssize_t (*)(mqd_t, char*, size_t, unsigned*, const struct timespec*));
#endif

#if MINIOS_MODULE_symlinks
_Static_assert(_POSIX_SYMLINK_MAX == 255 && SYMLINK_MAX >= _POSIX_SYMLINK_MAX, "target size");
_Static_assert(_POSIX_SYMLOOP_MAX == 8 && SYMLOOP_MAX >= _POSIX_SYMLOOP_MAX, "traversal limit");
MINIOS_SIGNATURE(symlink, int (*)(const char*, const char*));
MINIOS_SIGNATURE(symlinkat, int (*)(const char*, int, const char*));
MINIOS_SIGNATURE(readlink, ssize_t (*)(const char*, char*, size_t));
MINIOS_SIGNATURE(readlinkat, ssize_t (*)(int, const char*, char*, size_t));
#endif

#if MINIOS_MODULE_stdio
_Static_assert(EOF < 0 && BUFSIZ >= 256, "byte streams");
_Static_assert(_Generic(stdin, FILE*: 1, default: 0), "standard input");
MINIOS_SIGNATURE(printf, int (*)(const char*, ...));
MINIOS_SIGNATURE(vprintf, int (*)(const char*, va_list));
MINIOS_SIGNATURE(fprintf, int (*)(FILE*, const char*, ...));
MINIOS_SIGNATURE(vfprintf, int (*)(FILE*, const char*, va_list));
MINIOS_SIGNATURE(dprintf, int (*)(int, const char*, ...));
MINIOS_SIGNATURE(vdprintf, int (*)(int, const char*, va_list));
MINIOS_SIGNATURE(snprintf, int (*)(char*, size_t, const char*, ...));
MINIOS_SIGNATURE(vsnprintf, int (*)(char*, size_t, const char*, va_list));
MINIOS_SIGNATURE(sprintf, int (*)(char*, const char*, ...));
MINIOS_SIGNATURE(vsprintf, int (*)(char*, const char*, va_list));
MINIOS_SIGNATURE(asprintf, int (*)(char**, const char*, ...));
MINIOS_SIGNATURE(vasprintf, int (*)(char**, const char*, va_list));
MINIOS_SIGNATURE(fopen, FILE* (*)(const char*, const char*));
MINIOS_SIGNATURE(fdopen, FILE* (*)(int, const char*));
MINIOS_SIGNATURE(fclose, int (*)(FILE*));
MINIOS_SIGNATURE(freopen, FILE* (*)(const char*, const char*, FILE*));
MINIOS_SIGNATURE(fflush, int (*)(FILE*));
MINIOS_SIGNATURE(fileno, int (*)(FILE*));
MINIOS_SIGNATURE(flockfile, void (*)(FILE*));
MINIOS_SIGNATURE(ftrylockfile, int (*)(FILE*));
MINIOS_SIGNATURE(funlockfile, void (*)(FILE*));
MINIOS_SIGNATURE(setvbuf, int (*)(FILE*, char*, int, size_t));
MINIOS_SIGNATURE(setbuf, void (*)(FILE*, char*));
MINIOS_SIGNATURE(feof, int (*)(FILE*));
MINIOS_SIGNATURE(ferror, int (*)(FILE*));
MINIOS_SIGNATURE(clearerr, void (*)(FILE*));
MINIOS_SIGNATURE(fseeko, int (*)(FILE*, off_t, int));
MINIOS_SIGNATURE(fseek, int (*)(FILE*, long, int));
MINIOS_SIGNATURE(ftello, off_t (*)(FILE*));
MINIOS_SIGNATURE(ftell, long (*)(FILE*));
MINIOS_SIGNATURE(fgetpos, int (*)(FILE*, fpos_t*));
MINIOS_SIGNATURE(fsetpos, int (*)(FILE*, const fpos_t*));
MINIOS_SIGNATURE(rewind, void (*)(FILE*));
MINIOS_SIGNATURE(getc_unlocked, int (*)(FILE*));
MINIOS_SIGNATURE(fgetc, int (*)(FILE*));
MINIOS_SIGNATURE(getc, int (*)(FILE*));
MINIOS_SIGNATURE(getchar, int (*)(void));
MINIOS_SIGNATURE(getchar_unlocked, int (*)(void));
MINIOS_SIGNATURE(ungetc, int (*)(int, FILE*));
MINIOS_SIGNATURE(putc_unlocked, int (*)(int, FILE*));
MINIOS_SIGNATURE(fputc, int (*)(int, FILE*));
MINIOS_SIGNATURE(putc, int (*)(int, FILE*));
MINIOS_SIGNATURE(putchar, int (*)(int));
MINIOS_SIGNATURE(putchar_unlocked, int (*)(int));
MINIOS_SIGNATURE(fread, size_t (*)(void*, size_t, size_t, FILE*));
MINIOS_SIGNATURE(fwrite, size_t (*)(const void*, size_t, size_t, FILE*));
MINIOS_SIGNATURE(fgets, char* (*)(char*, int, FILE*));
MINIOS_SIGNATURE(fputs, int (*)(const char*, FILE*));
MINIOS_SIGNATURE(puts, int (*)(const char*));
MINIOS_SIGNATURE(getdelim, ssize_t (*)(char**, size_t*, int, FILE*));
MINIOS_SIGNATURE(getline, ssize_t (*)(char**, size_t*, FILE*));
#endif

_Static_assert(FNM_CASEFOLD == FNM_IGNORECASE, "case folding alias");
_Static_assert(_Generic(((glob_t*)0)->gl_pathc, size_t: 1, default: 0), "path count");
_Static_assert(_Generic(((glob_t*)0)->gl_offs, size_t: 1, default: 0), "leading slots");
_Static_assert(_Generic(((glob_t*)0)->gl_pathv, char**: 1, default: 0), "path vector");
MINIOS_SIGNATURE(fnmatch, int (*)(const char*, const char*, int));
MINIOS_SIGNATURE(glob, int (*)(const char*, int, int (*)(const char*, int), glob_t*));
MINIOS_SIGNATURE(globfree, void (*)(glob_t*));

_Static_assert(POLLRDBAND != 0 && POLLWRBAND != 0 && !(POLLRDBAND & POLLWRBAND), "band directions");
_Static_assert(!((POLLRDBAND | POLLWRBAND) & (POLLRDNORM | POLLWRNORM)), "band isolation");
#if MINIOS_MODULE_named_semaphore
MINIOS_SIGNATURE(sem_open, sem_t* (*)(const char*, int, ...));
MINIOS_SIGNATURE(sem_close, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_unlink, int (*)(const char*));
#endif
MINIOS_SIGNATURE(poll, int (*)(struct pollfd*, nfds_t, int));
MINIOS_SIGNATURE(ppoll, int (*)(struct pollfd*, nfds_t, const struct timespec*, const sigset_t*));
#if MINIOS_MODULE_select
MINIOS_SIGNATURE(select, int (*)(int, fd_set*, fd_set*, fd_set*, struct timeval*));
MINIOS_SIGNATURE(
    pselect,
    int (*)(int, fd_set*, fd_set*, fd_set*, const struct timespec*, const sigset_t*));
_Static_assert(sizeof(fd_set) * CHAR_BIT >= FD_SETSIZE, "descriptor set capacity");
#endif
MINIOS_SIGNATURE(getpgid, pid_t (*)(pid_t));
MINIOS_SIGNATURE(getpgrp, pid_t (*)(void));
MINIOS_SIGNATURE(setpgid, int (*)(pid_t, pid_t));
MINIOS_SIGNATURE(getsid, pid_t (*)(pid_t));
MINIOS_SIGNATURE(setsid, pid_t (*)(void));
MINIOS_SIGNATURE(wait, pid_t (*)(int*));
MINIOS_SIGNATURE(waitpid, pid_t (*)(pid_t, int*, int));
MINIOS_SIGNATURE(signal, minios_sighandler_t (*)(int, minios_sighandler_t));
MINIOS_SIGNATURE(sigaction, int (*)(int, const struct sigaction*, struct sigaction*));
MINIOS_SIGNATURE(sigaltstack, int (*)(const stack_t*, stack_t*));
MINIOS_SIGNATURE(sigsuspend, int (*)(const sigset_t*));
MINIOS_SIGNATURE(pause, int (*)(void));
MINIOS_SIGNATURE(posix_spawnattr_setsigdefault, int (*)(posix_spawnattr_t*, const sigset_t*));
MINIOS_SIGNATURE(posix_spawnattr_getsigdefault, int (*)(const posix_spawnattr_t*, sigset_t*));
MINIOS_SIGNATURE(sigpending, int (*)(sigset_t*));
MINIOS_SIGNATURE(raise, int (*)(int));
MINIOS_SIGNATURE(kill, int (*)(pid_t, int));
MINIOS_SIGNATURE(pthread_kill, int (*)(pthread_t, int));
MINIOS_SIGNATURE(sigqueue, int (*)(pid_t, int, union sigval));
MINIOS_SIGNATURE(sigwait, int (*)(const sigset_t*, int*));
MINIOS_SIGNATURE(sigwaitinfo, int (*)(const sigset_t*, siginfo_t*));
MINIOS_SIGNATURE(sigtimedwait, int (*)(const sigset_t*, siginfo_t*, const struct timespec*));
MINIOS_SIGNATURE(sigemptyset, int (*)(sigset_t*));
MINIOS_SIGNATURE(sigfillset, int (*)(sigset_t*));
MINIOS_SIGNATURE(sigaddset, int (*)(sigset_t*, int));
MINIOS_SIGNATURE(sigdelset, int (*)(sigset_t*, int));
MINIOS_SIGNATURE(sigismember, int (*)(const sigset_t*, int));
MINIOS_SIGNATURE(sigprocmask, int (*)(int, const sigset_t*, sigset_t*));
MINIOS_SIGNATURE(pthread_sigmask, int (*)(int, const sigset_t*, sigset_t*));
MINIOS_SIGNATURE(posix_spawnattr_setsigmask, int (*)(posix_spawnattr_t*, const sigset_t*));
MINIOS_SIGNATURE(posix_spawnattr_getsigmask, int (*)(const posix_spawnattr_t*, sigset_t*));

MINIOS_SIGNATURE(clock_gettime, int (*)(clockid_t, struct timespec*));
MINIOS_SIGNATURE(clock_getres, int (*)(clockid_t, struct timespec*));
MINIOS_SIGNATURE(nanosleep, int (*)(const struct timespec*, struct timespec*));
MINIOS_SIGNATURE(pthread_mutexattr_getpshared, int (*)(const pthread_mutexattr_t*, int*));
MINIOS_SIGNATURE(pthread_mutexattr_setpshared, int (*)(pthread_mutexattr_t*, int));
MINIOS_SIGNATURE(pthread_condattr_getpshared, int (*)(const pthread_condattr_t*, int*));
MINIOS_SIGNATURE(pthread_condattr_setpshared, int (*)(pthread_condattr_t*, int));
MINIOS_SIGNATURE(pthread_getschedparam, int (*)(pthread_t, int*, struct sched_param*));
MINIOS_SIGNATURE(pthread_setschedparam, int (*)(pthread_t, int, const struct sched_param*));
MINIOS_SIGNATURE(sched_getscheduler, int (*)(pid_t));
MINIOS_SIGNATURE(sched_setscheduler, int (*)(pid_t, int, const struct sched_param*));
MINIOS_SIGNATURE(sched_getparam, int (*)(pid_t, struct sched_param*));
MINIOS_SIGNATURE(sched_setparam, int (*)(pid_t, const struct sched_param*));
MINIOS_SIGNATURE(sched_get_priority_min, int (*)(int));
MINIOS_SIGNATURE(sched_get_priority_max, int (*)(int));
MINIOS_SIGNATURE(sched_rr_get_interval, int (*)(pid_t, struct timespec*));
MINIOS_SIGNATURE(sched_getcpu, int (*)(void));
MINIOS_SIGNATURE(pthread_cancel, int (*)(pthread_t));
MINIOS_SIGNATURE(pthread_setcancelstate, int (*)(int, int*));
MINIOS_SIGNATURE(pthread_setcanceltype, int (*)(int, int*));
MINIOS_SIGNATURE(pthread_testcancel, void (*)(void));
MINIOS_SIGNATURE(getenv, char* (*)(const char*));
MINIOS_SIGNATURE(execve, int (*)(const char*, char* const*, char* const*));
MINIOS_SIGNATURE(execv, int (*)(const char*, char* const*));
MINIOS_SIGNATURE(execvp, int (*)(const char*, char* const*));
MINIOS_SIGNATURE(execl, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(execlp, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(execle, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(
    posix_spawn,
    int (*)(
        pid_t*,
        const char*,
        const posix_spawn_file_actions_t*,
        const posix_spawnattr_t*,
        char* const*,
        char* const*));
MINIOS_SIGNATURE(
    posix_spawnp,
    int (*)(
        pid_t*,
        const char*,
        const posix_spawn_file_actions_t*,
        const posix_spawnattr_t*,
        char* const*,
        char* const*));
MINIOS_SIGNATURE(pipe, int (*)(int*));
MINIOS_SIGNATURE(pipe2, int (*)(int*, int));
MINIOS_SIGNATURE(fork, pid_t (*)(void));
MINIOS_SIGNATURE(_Fork, pid_t (*)(void));
MINIOS_SIGNATURE(pthread_atfork, int (*)(void (*)(void), void (*)(void), void (*)(void)));
MINIOS_SIGNATURE(
    clock_nanosleep,
    int (*)(clockid_t, int, const struct timespec*, struct timespec*));
MINIOS_SIGNATURE(sysconf, long (*)(int));
MINIOS_SIGNATURE(sem_init, int (*)(sem_t*, int, unsigned));
MINIOS_SIGNATURE(sem_destroy, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_post, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_wait, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_trywait, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_getvalue, int (*)(sem_t*, int*));
MINIOS_SIGNATURE(sem_timedwait, int (*)(sem_t*, const struct timespec*));
MINIOS_SIGNATURE(sem_clockwait, int (*)(sem_t*, clockid_t, const struct timespec*));
MINIOS_SIGNATURE(pthread_key_create, int (*)(pthread_key_t*, void (*)(void*)));
MINIOS_SIGNATURE(pthread_key_delete, int (*)(pthread_key_t));
MINIOS_SIGNATURE(pthread_getspecific, void* (*)(pthread_key_t));
MINIOS_SIGNATURE(pthread_setspecific, int (*)(pthread_key_t, const void*));

_Static_assert(sizeof(struct in6_addr) == 16, "IPv6 wire size");
_Static_assert(
    _Generic(IN6_IS_ADDR_V4COMPAT(&in6addr_any), int: 1, default: 0),
    "integer predicate");
_Static_assert(_Generic(&in6addr_loopback, const struct in6_addr*: 1, default: 0), "loopback type");
_Static_assert(
    _Generic(((struct ipv6_mreq*)0)->ipv6mr_interface, unsigned: 1, default: 0),
    "interface index");

MINIOS_SIGNATURE(htons, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(htonl, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(ntohs, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(ntohl, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(inet_addr, in_addr_t (*)(const char*));
MINIOS_SIGNATURE(inet_ntoa, char* (*)(struct in_addr));
MINIOS_SIGNATURE(inet_pton, int (*)(int, const char*, void*));
MINIOS_SIGNATURE(inet_ntop, const char* (*)(int, const void*, char*, socklen_t));
MINIOS_SIGNATURE(getprotoent, struct protoent* (*)(void));
MINIOS_SIGNATURE(getprotobyname, struct protoent* (*)(const char*));
MINIOS_SIGNATURE(getprotobynumber, struct protoent* (*)(int));
MINIOS_SIGNATURE(setprotoent, void (*)(int));
MINIOS_SIGNATURE(endprotoent, void (*)(void));
MINIOS_SIGNATURE(getservent, struct servent* (*)(void));
MINIOS_SIGNATURE(getservbyname, struct servent* (*)(const char*, const char*));
MINIOS_SIGNATURE(getservbyport, struct servent* (*)(int, const char*));
MINIOS_SIGNATURE(setservent, void (*)(int));
MINIOS_SIGNATURE(endservent, void (*)(void));

MINIOS_SIGNATURE(malloc, void* (*)(size_t));
MINIOS_SIGNATURE(calloc, void* (*)(size_t, size_t));
MINIOS_SIGNATURE(realloc, void* (*)(void*, size_t));
MINIOS_SIGNATURE(free, void (*)(void*));
MINIOS_SIGNATURE(aligned_alloc, void* (*)(size_t, size_t));
MINIOS_SIGNATURE(posix_memalign, int (*)(void**, size_t, size_t));
MINIOS_SIGNATURE(strdup, char* (*)(const char*));
MINIOS_SIGNATURE(strndup, char* (*)(const char*, size_t));
MINIOS_SIGNATURE(setenv, int (*)(const char*, const char*, int));
MINIOS_SIGNATURE(putenv, int (*)(char*));
MINIOS_SIGNATURE(unsetenv, int (*)(const char*));
MINIOS_SIGNATURE(clearenv, int (*)(void));
MINIOS_SIGNATURE(ftruncate, int (*)(int, off_t));
MINIOS_SIGNATURE(shm_open, int (*)(const char*, int, mode_t));
MINIOS_SIGNATURE(shm_unlink, int (*)(const char*));
MINIOS_SIGNATURE(mmap, void* (*)(void*, size_t, int, int, int, off_t));
MINIOS_SIGNATURE(mprotect, int (*)(void*, size_t, int));
MINIOS_SIGNATURE(munmap, int (*)(void*, size_t));
MINIOS_SIGNATURE(mlock, int (*)(const void*, size_t));
MINIOS_SIGNATURE(munlock, int (*)(const void*, size_t));
MINIOS_SIGNATURE(msync, int (*)(void*, size_t, int));

MINIOS_SIGNATURE(
    getaddrinfo,
    int (*)(const char*, const char*, const struct addrinfo*, struct addrinfo**));
MINIOS_SIGNATURE(
    getnameinfo,
    int (*)(const struct sockaddr*, socklen_t, char*, socklen_t, char*, socklen_t, int));
MINIOS_SIGNATURE(freeaddrinfo, void (*)(struct addrinfo*));
MINIOS_SIGNATURE(gai_strerror, const char* (*)(int));

#undef MINIOS_SIGNATURE
#endif  // MINIOS_BENCHMARK_THREAD_HEADERS_H
