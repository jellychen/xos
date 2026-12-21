/**
 * @file thread-paths.cc
 * @brief Checks filename matching, directory expansion and independent caller storage.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/fnmatch.h"
#include "user/include/glob.h"
#include "user/include/pthread.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

/**
 * @brief Separates malformed syntax, folded comparisons and component boundaries.
 */
void Patterns() noexcept {
    constexpr int  path          = FNM_PATHNAME | FNM_PERIOD;
    constexpr char kComponents[] = "*/*";
    if (fnmatch("", "", 0) || fnmatch("a*b*c", "abc", 0) || fnmatch("a*ab?d", "aababcd", 0) ||
        fnmatch("a[/b]", "a[/b]", path) || fnmatch("a[/b]", "ab", path) != FNM_NOMATCH ||
        fnmatch("*", "/x", 0) || fnmatch("*", "/x", path) != FNM_NOMATCH ||
        fnmatch(kComponents, "x/.y", path) != FNM_NOMATCH ||
        fnmatch(kComponents, "x/.y", FNM_PERIOD) || fnmatch("*/\\.*", "x/.y", path) ||
        fnmatch("*.*", ".x", path) != FNM_NOMATCH || fnmatch("*/.*", "x/.x", path) ||
        fnmatch("a?b", "a/b", path) != FNM_NOMATCH || fnmatch("[!x]", "/", path) != FNM_NOMATCH) {
        _exit(71);
    }
    if (fnmatch("\\?\\*\\[", "?*[", 0) || fnmatch("\\?", "\\z", FNM_NOESCAPE) ||
        fnmatch("[-x][]]", "-]", 0) || fnmatch("[!0-9]", "9", 0) != FNM_NOMATCH ||
        fnmatch("[a-fA-F0-9]", "C", 0) || fnmatch("[q", "[q", 0) ||
        fnmatch("[[.a.]-[.c.]][[=d=]]", "bd", 0) ||
        fnmatch("[[:alpha:]][[:digit:][:blank:]][[:xdigit:]]", "Q f", 0) ||
        fnmatch("[[:lower:]]", "X", 0) != FNM_NOMATCH ||
        fnmatch("Ab[A-Z][[:upper:]]", "aBcd", FNM_IGNORECASE) ||
        fnmatch("[!A-Z]", "c", FNM_CASEFOLD) != FNM_NOMATCH ||
        fnmatch("*a*a*a*a*a*a*a*a*a*a*a*a*a*a*b", "aaaaaaaaaaaaaaaaaaaaaaaa", 0) != FNM_NOMATCH) {
        _exit(72);
    }
}

/**
 * @brief Checks appending independent sorted batches and retaining prior string addresses.
 */
void Append() noexcept {
    glob_t list{};
    list.gl_offs = 2;
    if (glob("/bin/item[57]", GLOB_DOOFFS, nullptr, &list) || list.gl_pathc != 2 ||
        list.gl_pathv[0] || list.gl_pathv[1] || list.gl_pathv[4] ||
        strcmp(list.gl_pathv[2], "/bin/item5") || strcmp(list.gl_pathv[3], "/bin/item7")) {
        _exit(73);
    }
    char*         first  = list.gl_pathv[2];
    constexpr int append = GLOB_APPEND | GLOB_DOOFFS;
    if (glob("/b?n/it*m[0-3]", append, nullptr, &list) || list.gl_pathc != 6 ||
        list.gl_pathv[2] != first || list.gl_pathv[8] || strcmp(list.gl_pathv[4], "/bin/item0") ||
        strcmp(list.gl_pathv[7], "/bin/item3")) {
        _exit(74);
    }
    if (glob("/bin/not-here*", append, nullptr, &list) != GLOB_NOMATCH || list.gl_pathc != 6 ||
        glob("/bin/not-here*", append | GLOB_NOCHECK, nullptr, &list) || list.gl_pathc != 7 ||
        strcmp(list.gl_pathv[8], "/bin/not-here*") || list.gl_pathv[9]) {
        _exit(75);
    }
    errno = EBADF;
    globfree(&list);
    if (errno != EBADF) {
        _exit(76);
    }
}

/**
 * @brief Verifies directory-only suffixes, root handling and relative matches.
 */
void Directories() noexcept {
    glob_t list{};
    if (glob("/b[x-z]n", 0, nullptr, &list) != GLOB_NOMATCH) {
        _exit(77);
    }
    globfree(&list);
    if (glob("/b?n", GLOB_MARK, nullptr, &list) || list.gl_pathc != 1 ||
        strcmp(list.gl_pathv[0], "/bin/") || glob("/", GLOB_MARK | GLOB_APPEND, nullptr, &list) ||
        strcmp(list.gl_pathv[1], "/") ||
        glob("/bin/item?/", GLOB_APPEND, nullptr, &list) != GLOB_NOMATCH) {
        _exit(78);
    }
    globfree(&list);
    if (chdir("/bin") || glob("item[[:digit:]]", GLOB_NOSORT, nullptr, &list) ||
        list.gl_pathc != 8 || list.gl_pathv[8]) {
        _exit(79);
    }
    unsigned mask = 0;
    for (size_t i = 0; i < list.gl_pathc; ++i) {
        const char* name = list.gl_pathv[i];
        if (fnmatch("item[0-7]", name, 0)) {
            _exit(80);
        }
        mask |= 1u << (name[4] - '0');
    }
    globfree(&list);
    if (mask != 255 || chdir("/")) {
        _exit(81);
    }
}

/**
 * @brief Distinguishes explicitly requested hidden entries from wildcard matches.
 */
void Hidden() noexcept {
    const int fd = open("/.match", O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0 || close(fd)) {
        _exit(82);
    }
    glob_t list{};
    if (glob("/*match", 0, nullptr, &list) != GLOB_NOMATCH ||
        glob("/.m?tch", GLOB_APPEND, nullptr, &list) || list.gl_pathc != 1 ||
        strcmp(list.gl_pathv[0], "/.match") || glob("/.mat\\ch", GLOB_APPEND, nullptr, &list) ||
        list.gl_pathc != 2 ||
        glob("/.mat\\ch", GLOB_APPEND | GLOB_NOESCAPE, nullptr, &list) != GLOB_NOMATCH ||
        unlink("/.match")) {
        _exit(83);
    }
    globfree(&list);
}

/**
 * @brief Number of length errors observed on the main thread.
 */
unsigned g_errors = 0;

/**
 * @brief Validates the path and code delivered during traversal.
 * @param path Failed search prefix.
 * @param error Native resolution error.
 * @return Nonzero on the first callback to exercise explicit abort.
 */
int OnError(const char* path, int error) noexcept {
    if (error != ENAMETOOLONG || path[0] != '/' || strlen(path) != 301) {
        _exit(84);
    }
    return ++g_errors == 1;
}

/**
 * @brief Verifies arithmetic overflow, handler decisions and retained earlier paths.
 */
void Failures() noexcept {
    glob_t list{};
    list.gl_offs = SIZE_MAX;
    if (glob("/bin/item0", GLOB_DOOFFS, nullptr, &list) != GLOB_NOSPACE || list.gl_pathc) {
        _exit(85);
    }
    globfree(&list);
    char path[304];
    path[0] = '/';
    memset(path + 1, 'x', 300);
    strcpy(path + 301, "/*");
    if (glob("/bin/item0", 0, nullptr, &list) ||
        glob(path, GLOB_APPEND, OnError, &list) != GLOB_ABORTED ||
        glob(path, GLOB_APPEND, OnError, &list) != GLOB_NOMATCH ||
        glob(path, GLOB_APPEND | GLOB_ERR, OnError, &list) != GLOB_ABORTED || g_errors != 3 ||
        list.gl_pathc != 1 || strcmp(list.gl_pathv[0], "/bin/item0") || list.gl_pathv[1]) {
        _exit(86);
    }
    globfree(&list);
}

/**
 * @brief Checks links to directories, broken final links and trailing separators.
 */
void Links() noexcept {
#if MINIOS_MODULE_symlinks
    glob_t list{};
    if (symlink("/bin", "/match-dir") || symlink("/no-such-match", "/match-broken") ||
        glob("/match-*", GLOB_MARK, nullptr, &list) || list.gl_pathc != 2 ||
        strcmp(list.gl_pathv[0], "/match-broken") || strcmp(list.gl_pathv[1], "/match-dir/")) {
        _exit(94);
    }
    globfree(&list);
    if (glob("/match-*/item[01]", 0, nullptr, &list) || list.gl_pathc != 2 ||
        strcmp(list.gl_pathv[0], "/match-dir/item0") ||
        strcmp(list.gl_pathv[1], "/match-dir/item1") || unlink("/match-dir") ||
        unlink("/match-broken")) {
        _exit(95);
    }
    globfree(&list);
#endif
}

/**
 * @brief Fills the foreground page pool, verifies failed append and retries after reclamation.
 */
void Exhaust() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    glob_t list{};
    if (glob("/bin/item2", 0, nullptr, &list)) {
        _exit(96);
    }
    MiniOSCollectHeap();
    void*    slots[32]{};
    unsigned count = 0;
    while (count < 32) {
        void* slot =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
        if (slot == MAP_FAILED) {
            break;
        }
        slots[count++] = slot;
    }
    if (!count || count == 32 || errno != ENOMEM ||
        glob("/bin/item*", GLOB_APPEND, nullptr, &list) != GLOB_NOSPACE || list.gl_pathc != 1 ||
        strcmp(list.gl_pathv[0], "/bin/item2") || list.gl_pathv[1]) {
        _exit(97);
    }
    while (count) {
        if (munmap(slots[--count], 4096)) {
            _exit(98);
        }
    }
    if (glob("/bin/item*", GLOB_APPEND, nullptr, &list) || list.gl_pathc != 9 ||
        strcmp(list.gl_pathv[8], "/bin/item7") || list.gl_pathv[9]) {
        _exit(99);
    }
    globfree(&list);
#endif
}

/**
 * @brief Validates all eight sorted fixture paths, then releases the result.
 * @param argument Opaque identity passed back to the joining thread.
 * @return Original argument on success or null on failure.
 */
void* Enumerate(void* argument) noexcept {
    glob_t list{};
    bool   valid      = !glob("/bin/item[0-7]", 0, nullptr, &list) && list.gl_pathc == 8;
    char   expected[] = "/bin/item0";
    for (unsigned i = 0; valid && i < 8; ++i) {
        expected[9] = static_cast<char>('0' + i);
        valid       = !strcmp(list.gl_pathv[i], expected);
    }
    globfree(&list);
    return valid ? argument : nullptr;
}

/**
 * @brief Checks concurrent ownership and measures a complete sort and release cycle.
 */
void Measure() noexcept {
    pthread_t threads[2]{};
    for (auto& thread : threads) {
        if (pthread_create(&thread, nullptr, Enumerate, &thread)) {
            _exit(87);
        }
    }
    for (auto& thread : threads) {
        void* result = nullptr;
        if (pthread_join(thread, &result) || result != &thread) {
            _exit(88);
        }
    }
    timespec start{};
    timespec stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(89);
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (!Enumerate(&start)) {
            _exit(90);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(91);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 16 || elapsed > UINT32_MAX) {
        _exit(92);
    }
    const auto average = static_cast<unsigned>(elapsed) / 16;
    char       text[]  = "paths 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[6 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(93);
    }
}

}  // namespace

/**
 * @brief Reports success after path, error and concurrency checks.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Patterns();
    Append();
    Directories();
    Hidden();
    Failures();
    Links();
    Exhaust();
    Measure();
    _exit(63);
}
