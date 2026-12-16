/**
 * @file thread-residency.cc
 * @brief Verifies per-mapping page locks and synchronization for every native process ABI.
 */

#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

constexpr size_t kPage       = 4096;
constexpr int    kAccess     = PROT_READ | PROT_WRITE;
constexpr int    kInvalidate = MS_SYNC | MS_INVALIDATE;

/**
 * @brief Checks that synchronization errors leave page permissions and contents intact.
 * @param data Three consecutive mapped pages.
 */
void ValidateRange(unsigned char* data) noexcept {
    if (msync(data, kPage, 0) != -1 || errno != EINVAL || msync(data, 1, MS_INVALIDATE) != -1 ||
        errno != EINVAL || msync(data, 1, MS_SYNC | MS_ASYNC) != -1 || errno != EINVAL ||
        msync(data, 1, MS_ASYNC | 8) != -1 || errno != EINVAL ||
        msync(data + 1, kPage, MS_SYNC) != -1 || errno != EINVAL ||
        msync(data, static_cast<size_t>(-1), MS_SYNC) != -1 || errno != ENOMEM ||
        mlock(data, static_cast<size_t>(-1)) != -1 || errno != ENOMEM ||
        munlock(data, static_cast<size_t>(-1)) != -1 || errno != ENOMEM) {
        _exit(61);
    }
    if (msync(data, 0, MS_SYNC) || mlock(data, 0) || munlock(data, 0) ||
        msync(data, 3 * kPage, MS_ASYNC) || msync(data, 3 * kPage, kInvalidate)) {
        _exit(62);
    }
}

/**
 * @brief Confirms locks are private to each process, even for shared physical frames.
 * @param data Two locked pages and a third unlocked page.
 */
void ForkLocks(unsigned char* data) noexcept {
    const pid_t child = fork();
    if (!child) {
        if (msync(data, 2 * kPage, kInvalidate) || mlock(data + kPage, 1) ||
            msync(data, kPage, kInvalidate) || msync(data, kPage + 1, kInvalidate) != -1 ||
            errno != EBUSY || munlock(data, 2 * kPage) || msync(data, 2 * kPage, kInvalidate)) {
            _exit(63);
        }
        data[0] = 71;
        _exit(0);
    }
    int status = -1;
    if (child < 0 || waitpid(child, &status, 0) != child || status || data[0] != 71 ||
        msync(data, kPage, kInvalidate) != -1 || errno != EBUSY ||
        msync(data + kPage, 1, MS_ASYNC | MS_INVALIDATE) != -1 || errno != EBUSY) {
        _exit(64);
    }
}

/**
 * @brief A hole must not leave an earlier page accidentally locked or unlocked.
 * @param data Three consecutive unlocked pages.
 */
void CheckRollback(unsigned char* data) noexcept {
    if (munmap(data + kPage, kPage) || mlock(data, 3 * kPage) != -1 || errno != ENOMEM ||
        msync(data, 1, kInvalidate) || msync(data, 3 * kPage, MS_SYNC) != -1 || errno != ENOMEM ||
        mlock(data, 1) || munlock(data, 3 * kPage) != -1 || errno != ENOMEM ||
        msync(data, 1, kInvalidate) != -1 || errno != EBUSY || munmap(data, kPage) ||
        munmap(data + 2 * kPage, kPage)) {
        _exit(65);
    }
    auto* fresh = static_cast<unsigned char*>(
        mmap(nullptr, 3 * kPage, kAccess, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (fresh == MAP_FAILED || msync(fresh, 3 * kPage, kInvalidate) || fresh[0] ||
        munmap(fresh, 3 * kPage)) {
        _exit(66);
    }
}

}  // namespace

/**
 * @brief Tests partial endpoints, overlapping locks and permissions independently of residency.
 */
extern "C" [[noreturn]] void _start() noexcept {
    auto* data = static_cast<unsigned char*>(
        mmap(nullptr, 3 * kPage, PROT_NONE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    if (data == MAP_FAILED || msync(data, 3 * kPage, kInvalidate) ||
        mprotect(data, 3 * kPage, kAccess)) {
        _exit(67);
    }
    ValidateRange(data);
    if (mlock(data + kPage - 1, 2) || mlock(data + 1, 1) || msync(data, 2 * kPage, MS_SYNC) ||
        msync(data + 2 * kPage, 1, kInvalidate)) {
        _exit(68);
    }
    ForkLocks(data);
    if (mprotect(data, kPage, PROT_NONE) || msync(data, 1, kInvalidate) != -1 || errno != EBUSY ||
        munlock(data, 1) || msync(data, 1, kInvalidate) || mprotect(data, kPage, kAccess) ||
        data[0] != 71 || msync(data + kPage, 1, kInvalidate) != -1 || errno != EBUSY ||
        munlock(data + 2 * kPage - 1, 1) || msync(data, 3 * kPage, kInvalidate)) {
        _exit(69);
    }
    CheckRollback(data);
    _exit(52);
}
