/**
 * @file thread-reserve.cc
 * @brief Forces device allocation rollback while every physical frame is accounted for.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kPage = 4096;
#if defined(MINIOS_FOREGROUND_USER)
constexpr unsigned kLimit = 32;
#else
constexpr unsigned kLimit = 512;
#endif
constinit void* g_pages[kLimit]{};

/**
 * @brief Allocates all remaining writable pages and verifies their initial contents.
 * @param count Number of pages already retained.
 * @return Total number of live pages when the allocator reports ENOMEM.
 */
unsigned Exhaust(unsigned count) noexcept {
    while (count < kLimit) {
        void* storage =
            mmap(nullptr, kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (storage == MAP_FAILED) {
            if (errno != ENOMEM || count < 4) {
                _exit(101);
            }
            return count;
        }
        auto* page = static_cast<volatile unsigned char*>(storage);
        if (page[0] || page[kPage - 1]) {
            _exit(102);
        }
        page[0]          = static_cast<unsigned char>(count);
        page[kPage - 1]  = static_cast<unsigned char>(~count);
        g_pages[count++] = storage;
    }
    _exit(103);
}

/**
 * @brief Verifies a retained page before returning it for device allocation.
 * @param count Current number of retained pages.
 */
void Release(unsigned& count) noexcept {
    const auto* page = static_cast<const volatile unsigned char*>(g_pages[--count]);
    if (page[0] != static_cast<unsigned char>(count) ||
        page[kPage - 1] != static_cast<unsigned char>(~count) || munmap(g_pages[count], kPage)) {
        _exit(104);
    }
}

}  // namespace

/**
 * @brief Fails each endpoint allocation in turn and checks that all frames return on close.
 */
extern "C" [[noreturn]] void _start() noexcept {
#if !defined(MINIOS_FOREGROUND_USER)
    /*
     * Pin the extended mapping tables in both layouts. Otherwise the larger pool
     * crosses the initial aperture and spends two extra pages on translation.
     */
    constexpr size_t span  = 257 * kPage;
    auto*            guard = mmap(
        nullptr, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (guard == MAP_FAILED) {
        _exit(111);
    }
    static_cast<volatile unsigned char*>(guard)[0] = 57;

#endif
    constexpr int flags     = O_NOCTTY | O_RDWR;
    unsigned      count     = Exhaust(0);
    const auto    available = count;
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned missing = 0; missing < 2; ++missing) {
            if (posix_openpt(flags) != -1 || errno != EAGAIN) {
                _exit(105 + missing);
            }
            Release(count);
        }
        const int master = posix_openpt(flags);
        char      path[32]{};
        if (master != 3 || grantpt(master) || unlockpt(master) ||
            ptsname_r(master, path, sizeof(path)) || strcmp(path, "/dev/pts/0") ||
            open(path, flags) != -1 || errno != ENOMEM) {
            _exit(107);
        }
        Release(count);
        const int slave = open(path, flags);
        char      data[2]{};
        if (slave != 4 || write(master, "x\n", 2) != 2 || read(slave, data, 2) != 2 ||
            memcmp(data, "x\n", 2) || close(slave) || close(master)) {
            _exit(108);
        }
        count = Exhaust(count);
        if (count != available) {
            _exit(109);
        }
    }
    while (count) {
        Release(count);
    }

#if !defined(MINIOS_FOREGROUND_USER)
    if (static_cast<volatile unsigned char*>(guard)[0] != 57 || munmap(guard, span)) {
        _exit(112);
    }
    char text[] = "reserve 000\n";
    text[8] += available / 100;
    text[9] += available / 10 % 10;
    text[10] += available % 10;
    _exit(write(1, text, sizeof(text) - 1) == sizeof(text) - 1 ? 71 : 110);
#else
    _exit(71);
#endif
}
