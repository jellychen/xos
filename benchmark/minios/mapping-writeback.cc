/**
 * @file mapping-writeback.cc
 * @brief Verifies asynchronous writeback across two boots with no intervening close or unmap.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"

namespace {

constexpr size_t kPage      = 4096;
constexpr char   kPath[]    = "/writeback-probe";
constexpr char   kShared[]  = "mapped-value-807261";
constexpr char   kPrivate[] = "hidden-value-563042";
constexpr char   kReady[]   = "writeback: issuing request\n";

/**
 * @brief Confirms the committed view after a fresh boot with the same disk image.
 * @param fd Descriptor opened on the second boot.
 */
[[noreturn]] void Verify(int fd) noexcept {
    char bytes[sizeof(kShared)]{};
    if (pread(fd, bytes, sizeof(bytes), 0) != sizeof(bytes) || close(fd)) {
        _exit(61);
    }
    for (size_t i = 0; i < sizeof(kShared); ++i) {
        if (bytes[i] != kShared[i]) {
            _exit(62);
        }
    }
    _exit(0);
}

}  // namespace

/**
 * @brief Issues one asynchronous flush and then stays in user mode until the VM stops.
 */
extern "C" [[noreturn]] void _start() noexcept {
    const int previous = open(kPath, O_RDONLY);
    if (previous >= 0) {
        Verify(previous);
    }
    if (errno != ENOENT) {
        _exit(63);
    }

    const int fd = open(kPath, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || ftruncate(fd, kPage) || fsync(fd)) {
        _exit(64);
    }
    constexpr int access = PROT_READ | PROT_WRITE;
    auto*         shared = static_cast<char*>(mmap(nullptr, kPage, access, MAP_SHARED, fd, 0));
    auto*         copy   = static_cast<char*>(mmap(nullptr, kPage, access, MAP_PRIVATE, fd, 0));
    if (shared == MAP_FAILED || copy == MAP_FAILED) {
        _exit(65);
    }

    __builtin_memcpy(copy, kPrivate, sizeof(kPrivate));
    if (msync(copy, kPage, MS_SYNC)) {
        _exit(66);
    }
    __builtin_memcpy(shared, kShared, sizeof(kShared));
    if (mlock(shared, kPage) || msync(shared, kPage, MS_INVALIDATE | MS_ASYNC) != -1 ||
        errno != EBUSY || munlock(shared, kPage) ||
        write(1, kReady, sizeof(kReady) - 1) != sizeof(kReady) - 1 ||
        msync(shared, kPage, MS_ASYNC | MS_INVALIDATE)) {
        _exit(67);
    }

    /*
     * No more system calls. A solitary runnable thread still needs a writeback deadline.
     */
    while (__atomic_load_n(shared, __ATOMIC_RELAXED) == kShared[0]) {
        __atomic_signal_fence(__ATOMIC_ACQUIRE);
    }
    _exit(68);
}
