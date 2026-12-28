/**
 * @file thread-locale.cc
 * @brief Category snapshots, rollback, thread selection and language information.
 */

#include "thread-timing.h"

#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/langinfo.h"
#include "user/include/limits.h"
#include "user/include/locale.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/strings.h"
#include "user/include/sys/mman.h"
#include "user/include/wchar.h"

namespace {

/**
 * @brief Exercises a complete locale ownership cycle without changing the process default.
 */
void Cycle() noexcept {
    auto handle = newlocale(LC_ALL_MASK, "POSIX", nullptr);
    if (!handle || uselocale(handle) != LC_GLOBAL_LOCALE || uselocale(nullptr) != handle ||
        strcmp(getlocalename_l(LC_ALL, handle), "C") || strcmp(nl_langinfo(DAY_1), "Sunday") ||
        strcmp(nl_langinfo_l(ABMON_12, handle), "Dec") || strcmp(nl_langinfo(RADIXCHAR), ".") ||
        *nl_langinfo(-1) || MB_CUR_MAX != 1 || !isalpha_l('D', handle) ||
        strncasecmp_l("ab0", "AB1", 2, handle) || uselocale(LC_GLOBAL_LOCALE) != handle) {
        _exit(141);
    }
    freelocale(handle);
}

/**
 * @brief Leaves the active locale untouched on a failed snapshot allocation.
 */
void Pressure() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    MiniOSCollectHeap();
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        auto* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    errno = 0;
    if (!count || count == 32 || duplocale(LC_GLOBAL_LOCALE) || errno != ENOMEM ||
        uselocale(nullptr) != LC_GLOBAL_LOCALE) {
        _exit(142);
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            _exit(143);
        }
    }
#endif
    Cycle();
}

/**
 * @brief Verifies byte functions with an explicit locale and independent object lifetimes.
 */
void Objects() noexcept {
    auto base = newlocale(LC_CTYPE_MASK, "C", nullptr);
    auto copy = duplocale(base);
    char key[5]{};
    if (!base || !copy || copy == base || newlocale(-1, "C", base) || errno != EINVAL ||
        newlocale(LC_ALL_MASK, "unknown", base) || errno != ENOENT ||
        strcmp(getlocalename_l(LC_ALL, base), "C") ||
        strcmp(nl_langinfo_l(CODESET, copy), "ISO-8859-1") || !isalnum_l('0', base) ||
        !isblank_l('\t', base) || !iscntrl_l(1, base) || !isdigit_l('7', base) ||
        !isgraph_l('*', base) || !islower_l('c', base) || !isprint_l(' ', base) ||
        !ispunct_l('/', base) || !isspace_l('\n', base) || !isupper_l('T', base) ||
        !isxdigit_l('E', base) || isalpha_l(255, base) || tolower_l('P', base) != 'p' ||
        toupper_l('q', base) != 'Q' || strcoll_l("A", "B", base) >= 0 ||
        strcasecmp_l("s", "S", base) || strxfrm_l(key, "abcd", 5, base) != 4 ||
        strcmp(key, "abcd") || strcmp(strerror_l(ENOENT, base), strerror(ENOENT))) {
        _exit(144);
    }
    base = newlocale(LC_TIME_MASK, "C", base);
    if (!base) {
        _exit(145);
    }
    freelocale(base);
    if (strcmp(getlocalename_l(LC_TIME, copy), "C")) {
        _exit(146);
    }
    freelocale(copy);
}

#if MINIOS_MODULE_utf8
/**
 * @brief Checks that changing another thread's locale cannot consume our conversion prefix.
 * @param argument Shared immutable locale handle.
 * @return Original handle after restoring the initial thread state.
 */
void* Convert(void* argument) noexcept {
    auto    handle = static_cast<locale_t>(argument);
    wchar_t value  = 0;
    if (uselocale(handle) != LC_GLOBAL_LOCALE || MB_CUR_MAX != 4 ||
        mbrtowc(&value, "\xe4", 1, nullptr) != static_cast<size_t>(-2)) {
        _exit(147);
    }
    errno = EINTR;
    sched_yield();
    if (mbrtowc(&value, "\xb8\xad", 2, nullptr) != 2 || value != 0x4e2d || errno != EINTR ||
        strcmp(nl_langinfo(CODESET), "UTF-8") || uselocale(LC_GLOBAL_LOCALE) != handle ||
        MB_CUR_MAX != 1) {
        _exit(148);
    }
    return handle;
}

/**
 * @brief Tests environment selection, mixed names, rollback and concurrent locale users.
 */
void Categories() noexcept {
    if (clearenv() || setenv("LANG", "C.UTF-8", 1) || setenv("LC_CTYPE", "C", 1) ||
        !setlocale(LC_ALL, "") || MB_CUR_MAX != 1 ||
        strcmp(setlocale(LC_TIME, nullptr), "C.UTF-8")) {
        _exit(149);
    }
    char mixed[48]{};
    strcpy(mixed, setlocale(LC_ALL, nullptr));
    auto saved = duplocale(LC_GLOBAL_LOCALE);
    if (!saved || strcmp(getlocalename_l(LC_ALL, saved), mixed) || setenv("LC_ALL", "C.utf8", 1) ||
        !setlocale(LC_ALL, "") || MB_CUR_MAX != 4 || unsetenv("LC_ALL") ||
        setenv("LC_TIME", "missing", 1) || setlocale(LC_ALL, "") || errno != ENOENT ||
        strcmp(setlocale(LC_ALL, nullptr), "C.UTF-8") || !setlocale(LC_ALL, mixed) ||
        MB_CUR_MAX != 1 || clearenv() || !setlocale(LC_ALL, "")) {
        _exit(150);
    }
    saved = newlocale(LC_CTYPE_MASK, "C.UTF-8", saved);
    if (!saved || strcmp(getlocalename_l(LC_ALL, saved), "C.UTF-8")) {
        _exit(151);
    }
    pthread_t workers[3]{};
    for (auto& worker : workers) {
        if (pthread_create(&worker, nullptr, Convert, saved)) {
            _exit(152);
        }
    }
    for (auto worker : workers) {
        void* result = nullptr;
        if (pthread_join(worker, &result) || result != saved || MB_CUR_MAX != 1) {
            _exit(153);
        }
    }
    freelocale(saved);
}
#endif

}  // namespace

/**
 * @brief Runs in the initial C locale, including in a build without UTF-8.
 */
extern "C" [[noreturn]] void _start() noexcept {
    const auto* conventions = localeconv();
    if (strcmp(setlocale(LC_ALL, nullptr), "C") || strcmp(conventions->decimal_point, ".") ||
        *conventions->thousands_sep || conventions->frac_digits != CHAR_MAX || setlocale(-1, "C") ||
        errno != EINVAL || setlocale(LC_TIME, "absent") || errno != ENOENT) {
        _exit(154);
    }
    Pressure();
    Objects();
#if MINIOS_MODULE_utf8
    Categories();
#else
    if (setlocale(LC_ALL, "C.UTF-8") || errno != ENOENT || MB_CUR_MAX != 1) {
        _exit(155);
    }
#endif
    MeasureCycles("locale", Cycle);
    _exit(76);
}
