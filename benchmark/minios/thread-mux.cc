/**
 * @file thread-mux.cc
 * @brief Tests native descriptor-set and poll semantics, including sparse and split-page input.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/select.h"
#include "user/include/unistd.h"

namespace {

constexpr timespec kZero{};

#if MINIOS_MODULE_select
/**
 * @brief Exercises the upper bound, simultaneous ready bits and all-or-nothing publication.
 */
void Sets() noexcept {
    constexpr int high = FD_SETSIZE - 1;
    int           file = open("/bin/item0", O_RDONLY);
    if (file < 0 || dup2(file, high) != high) {
        _exit(61);
    }
    fd_set readers;
    FD_ZERO(&readers);
    FD_SET(file, &readers);
    FD_SET(high, &readers);
    fd_set  writers    = readers;
    fd_set  exceptions = readers;
    timeval zero{};
    if (select(FD_SETSIZE, &readers, &writers, &exceptions, &zero) != 6 ||
        !FD_ISSET(file, &readers) || !FD_ISSET(high, &readers) || !FD_ISSET(file, &writers) ||
        !FD_ISSET(high, &writers) || !FD_ISSET(file, &exceptions) || !FD_ISSET(high, &exceptions)) {
        _exit(62);
    }
    FD_CLR(high, &readers);
    if (FD_ISSET(high, &readers) || close(high) ||
        pselect(FD_SETSIZE, &readers, &writers, &exceptions, &kZero, nullptr) != -1 ||
        errno != EBADF || !FD_ISSET(high, &writers) || !FD_ISSET(high, &exceptions) ||
        !FD_ISSET(file, &readers)) {
        _exit(63);
    }
    timeval invalid{0, 1000000};
    if (select(-1, nullptr, nullptr, nullptr, &zero) != -1 || errno != EINVAL ||
        pselect(FD_SETSIZE + 1, nullptr, nullptr, nullptr, &kZero, nullptr) != -1 ||
        errno != EINVAL || select(file + 1, &readers, nullptr, nullptr, &invalid) != -1 ||
        errno != EINVAL || !FD_ISSET(file, &readers) || close(file)) {
        _exit(64);
    }
    FD_SET(high, &readers);
    if (pselect(0, &readers, nullptr, nullptr, &kZero, nullptr) || FD_ISSET(high, &readers) ||
        FD_ISSET(file, &readers)) {
        _exit(65);
    }
}

/**
 * @brief Checks cross-page high bits and failure rollback with an inaccessible third set.
 * @param memory Two contiguous user virtual pages.
 * @param reader Empty pipe read end.
 */
void SplitSet(unsigned char* memory, int reader) noexcept {
    auto*         set  = reinterpret_cast<fd_set*>(memory + 4096 - 8);
    constexpr int high = FD_SETSIZE - 1;
    FD_ZERO(set);
    FD_SET(high, set);
    FD_SET(reader, set);
    if (dup2(reader, high) != high || pselect(FD_SETSIZE, set, nullptr, nullptr, &kZero, nullptr) ||
        FD_ISSET(high, set) || FD_ISSET(reader, set) || close(high)) {
        _exit(66);
    }
    fd_set saved{};
    FD_SET(reader, &saved);
    if (mprotect(memory + 4096, 4096, PROT_NONE) ||
        pselect(FD_SETSIZE, &saved, nullptr, set, &kZero, nullptr) != -1 || errno != EFAULT ||
        !FD_ISSET(reader, &saved) || mprotect(memory + 4096, 4096, PROT_READ | PROT_WRITE)) {
        _exit(67);
    }
}
#endif

/**
 * @brief Verifies independent repeated entries and unconditional invalid, error and hangup events.
 */
void Events() noexcept {
    int   ends[2];
    auto* memory = static_cast<unsigned char*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0));
    if (memory == MAP_FAILED || pipe(ends)) {
        _exit(68);
    }
#if MINIOS_MODULE_select
    SplitSet(memory, ends[0]);
#endif
    auto* entries = reinterpret_cast<pollfd*>(memory + 4096 - 4);
    entries[0]    = {-1, POLLIN, 93};
    entries[1]    = {ends[1], POLLOUT | POLLWRNORM, 93};
    entries[2]    = {ends[0], POLLIN, 93};
    entries[3]    = {ends[0], POLLRDNORM, 93};
    entries[4]    = {FD_SETSIZE - 1, 0, 93};
    if (ppoll(entries, 5, &kZero, nullptr) != 2 || entries[0].revents ||
        entries[1].revents != (POLLOUT | POLLWRNORM) || entries[2].revents || entries[3].revents ||
        entries[4].revents != POLLNVAL) {
        _exit(69);
    }
    if (write(ends[1], "k", 1) != 1 || close(ends[1]) ||
        ppoll(entries + 2, 2, &kZero, nullptr) != 2 || entries[2].revents != (POLLIN | POLLHUP) ||
        entries[3].revents != (POLLRDNORM | POLLHUP) || entries[3].fd != ends[0] ||
        entries[3].events != POLLRDNORM) {
        _exit(70);
    }
    char byte = 0;
    if (read(ends[0], &byte, 1) != 1 || byte != 'k' || poll(entries + 2, 1, 0) != 1 ||
        entries[2].revents != POLLHUP) {
        _exit(71);
    }
#if MINIOS_MODULE_select
    fd_set input{};
    FD_SET(ends[0], &input);
    if (pselect(ends[0] + 1, &input, nullptr, nullptr, &kZero, nullptr) != 1 ||
        !FD_ISSET(ends[0], &input) || read(ends[0], &byte, 1)) {
        _exit(72);
    }
#endif
    if (close(ends[0]) || pipe(ends) || close(ends[0])) {
        _exit(73);
    }
    entries[0] = {ends[1], 0, 0};
    if (ppoll(entries, 1, &kZero, nullptr) != 1 || entries[0].revents != POLLERR ||
        close(ends[1]) || munmap(memory, 8192)) {
        _exit(74);
    }
}

}  // namespace

/**
 * @brief Reports success only after snapshot, failure and timeout checks.
 */
extern "C" [[noreturn]] void _start() noexcept {
#if !MINIOS_MODULE_mqueue
    /*
     * Disabled queue limits are recognized but have no configured value.
     * Unknown names instead set EINVAL, so preserve a distinct sentinel.
     */
    errno = EBUSY;
    if (sysconf(_SC_MQ_OPEN_MAX) != -1 || errno != EBUSY || sysconf(_SC_MQ_PRIO_MAX) != -1 ||
        errno != EBUSY) {
        _exit(75);
    }
#endif
#if MINIOS_MODULE_select
    Sets();
#endif
    Events();
    _exit(59);
}
