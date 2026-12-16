/**
 * @file thread-truncate.cc
 * @brief Checks object lifetime and access faults across resizing and process switches.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

constexpr size_t kPage   = 4096;
constexpr int    kAccess = PROT_READ | PROT_WRITE;
constexpr char   kName[] = "/resize-test";

/**
 * @brief Expects the child to terminate on the first access to an unavailable page.
 * @param address Page in a shared or private view.
 * @param fd If nonnegative, child shortens the object before the access.
 * @param write Perform a store instead of a load.
 * @param signal Expected signal number in the child's wait status.
 */
void ExpectFault(unsigned char* address, int fd, bool write, int signal) noexcept {
    const pid_t child = fork();
    if (!child) {
        if (fd >= 0 && ftruncate(fd, kPage - 3)) {
            _exit(71);
        }
        volatile unsigned char* probe = address;
        if (write) {
            *probe = 99;
        }
        _exit(*probe ? 72 : 73);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != signal) {
        _exit(74);
    }
}

/**
 * @brief Exercises two view types and an independently opened descriptor after unlink.
 */
void ResizeViews() noexcept {
    const int fd     = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    const int other  = shm_open(kName, O_RDWR, 0);
    const int reader = shm_open(kName, O_RDONLY, 0);
    if (fd < 0 || other < 0 || ftruncate(fd, 2 * kPage)) {
        _exit(61);
    }
    if (reader < 0 || ftruncate(reader, 0) != -1 || (errno != EBADF && errno != EINVAL) ||
        close(reader) || ftruncate(other, -1) != -1 || errno != EINVAL ||
        lseek(other, 0, SEEK_END) != 2 * kPage || lseek(other, 19, SEEK_SET) != 19) {
        _exit(76);
    }
    auto* shared =
        static_cast<unsigned char*>(mmap(nullptr, 2 * kPage, kAccess, MAP_SHARED, fd, 0));
    auto* copy =
        static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, MAP_PRIVATE, other, kPage));
    if (shared == MAP_FAILED || copy == MAP_FAILED || shm_unlink(kName) || close(fd)) {
        _exit(62);
    }
    auto* hidden =
        static_cast<unsigned char*>(mmap(nullptr, 3 * kPage, PROT_NONE, MAP_PRIVATE, other, 0));
    if (hidden == MAP_FAILED || mprotect(hidden, 2 * kPage, kAccess) ||
        mlock(hidden, 3 * kPage) != -1 || errno != EAGAIN ||
        msync(hidden, 2 * kPage, MS_SYNC | MS_INVALIDATE) || munmap(hidden, 3 * kPage)) {
        _exit(87);
    }
    shared[kPage - 4] = 31;
    shared[kPage - 2] = 32;
    shared[kPage]     = 33;
    copy[0]           = 44;

    /*
     * The inactive parent must lose both aliases. A new child inherits the
     * reservation even though the physical page is gone.
     */
    ExpectFault(shared + kPage, other, false, SIGBUS);
    if (shared[kPage - 4] != 31 || shared[kPage - 2] || lseek(other, 0, SEEK_CUR) != 19 ||
        lseek(other, 0, SEEK_END) != kPage - 3 || pread(other, shared + kPage, 1, 0) != -1 ||
        errno != EFAULT) {
        _exit(63);
    }
    ExpectFault(copy, -1, true, SIGBUS);
    ExpectFault(shared + kPage, -1, false, SIGBUS);
    if (mprotect(shared + kPage, kPage, PROT_NONE)) {
        _exit(64);
    }
    ExpectFault(shared + kPage, -1, false, SIGSEGV);
    auto* spare = static_cast<unsigned char*>(
        mmap(nullptr, kPage, kAccess, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (spare == MAP_FAILED || spare == shared + kPage || spare == copy ||
        mprotect(shared + kPage, kPage, kAccess) || ftruncate(other, 2 * kPage) || shared[kPage] ||
        copy[0]) {
        _exit(65);
    }
    /*
     * Failure to grow a live object must not invalidate either kind of alias.
     */
    shared[kPage] = 49;
    copy[0]       = 50;
    if (ftruncate(other, 16 * 1024 * 1024) != -1 ||
#if defined(MINIOS_FOREGROUND_USER)
        errno != ENOMEM ||
#else
        errno != EFBIG ||
#endif
        lseek(other, 0, SEEK_END) != 2 * kPage || shared[kPage] != 49 || copy[0] != 50) {
        _exit(77);
    }
    shared[kPage]      = 53;
    copy[0]            = 54;
    unsigned char byte = 0;
    if (pread(other, &byte, 1, kPage) != 1 || byte != 53 || shared[kPage] != 53 ||
        munmap(shared + kPage, kPage) || ftruncate(other, 0) || ftruncate(other, 2 * kPage) ||
        shared[0] || copy[0] || close(other) || munmap(spare, kPage) || munmap(copy, kPage) ||
        munmap(shared, kPage)) {
        _exit(66);
    }
}

/**
 * @brief A mapping may precede its backing pages and outlive every open description.
 */
void EmptyView() noexcept {
    const int fd = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    auto* bytes = static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, MAP_SHARED, fd, kPage));
    if (fd < 0 || bytes == MAP_FAILED) {
        _exit(67);
    }
    if (mlock(bytes, 1) != -1 || errno != EAGAIN || msync(bytes, 1, MS_SYNC | MS_INVALIDATE)) {
        _exit(85);
    }
    ExpectFault(bytes, -1, true, SIGBUS);
    if (ftruncate(fd, kPage + 1) || bytes[0] || bytes[1]) {
        _exit(68);
    }
    auto* alias =
        static_cast<unsigned char*>(mmap(nullptr, kPage, PROT_NONE, MAP_SHARED, fd, kPage));
    if (alias == MAP_FAILED || mlock(alias, kPage) || mprotect(alias, kPage, PROT_READ) ||
        mlock(bytes, kPage) || munlock(alias, 1) || msync(alias, 1, MS_SYNC | MS_INVALIDATE) ||
        msync(bytes, 1, MS_SYNC | MS_INVALIDATE) != -1 || errno != EBUSY || munmap(alias, kPage)) {
        _exit(86);
    }
    bytes[0] = 15;
    bytes[1] = 16;
    if (ftruncate(fd, kPage + 2) || bytes[0] != 15 || bytes[1] || close(fd)) {
        _exit(69);
    }
    const int replacement = shm_open(kName, O_RDWR | O_TRUNC, 0);
    if (replacement < 0 || shm_unlink(kName) || close(replacement) ||
        msync(bytes, kPage, MS_SYNC | MS_INVALIDATE)) {
        _exit(70);
    }
    ExpectFault(bytes, -1, false, SIGBUS);
    if (munmap(bytes, kPage)) {
        _exit(75);
    }
}

/*
 * The reader and the resizing thread alternate ownership of the second page.
 * The barrier itself is independent of the object under test.
 */
pthread_barrier_t  g_boundary{};
constexpr unsigned kCycles = 8;

/**
 * @brief Synchronizes the access and resize phases on every participating processor.
 */
void Rendezvous() noexcept {
    const int result = pthread_barrier_wait(&g_boundary);
    if (result && result != PTHREAD_BARRIER_SERIAL_THREAD) {
        _exit(78);
    }
}

/**
 * @brief Uses the same virtual address repeatedly, even when the worker migrates.
 * @param argument Two-page mapping owned by the joining thread.
 * @return The original address after the final cycle.
 */
void* Worker(void* argument) noexcept {
    auto* bytes = static_cast<volatile unsigned char*>(argument);
    for (unsigned i = 0; i < kCycles; ++i) {
        if (bytes[0] != 93 || bytes[kPage]) {
            _exit(79);
        }
        bytes[kPage] = static_cast<unsigned char>(i + 1);
        Rendezvous();
        Rendezvous();
    }
    return argument;
}

/**
 * @brief Repeatedly replaces a mapped page while a sibling holds the original pointer.
 */
void ThreadViews() noexcept {
    const int fd = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || shm_unlink(kName) || ftruncate(fd, 2 * kPage)) {
        _exit(80);
    }
    auto* data = static_cast<unsigned char*>(mmap(nullptr, 2 * kPage, kAccess, MAP_SHARED, fd, 0));
    if (data == MAP_FAILED || pthread_barrier_init(&g_boundary, nullptr, 2)) {
        _exit(81);
    }

    data[0] = 93;
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, Worker, data)) {
        _exit(82);
    }
    for (unsigned i = 0; i < kCycles; ++i) {
        Rendezvous();
        if (data[kPage] != i + 1 || ftruncate(fd, kPage) || ftruncate(fd, 2 * kPage)) {
            _exit(83);
        }
        Rendezvous();
    }
    void* result = nullptr;
    if (pthread_join(thread, &result) || result != data || pthread_barrier_destroy(&g_boundary) ||
        data[kPage] || munmap(data, 2 * kPage) || close(fd)) {
        _exit(84);
    }
}

}  // namespace

/**
 * @brief Publishes the success marker only after all mappings have been removed.
 */
extern "C" [[noreturn]] void _start() noexcept {
    ResizeViews();
    EmptyView();
    ThreadViews();
    _exit(51);
}
