/**
 * @file thread-named.cc
 * @brief Independent opens, offset aliases and unlink lifetime of named POSIX shared memory.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/semaphore.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/*
 * Both processes reopen this name at a one-page offset with read-write access.
 */
constexpr char   kName[] = "/mapped-channel";
constexpr size_t kPage   = 4096;
constexpr int    kAccess = PROT_READ | PROT_WRITE;

/**
 * @brief Exchange mapped at different addresses in the producer and consumer.
 */
struct Packet {
    /**
     * @brief Child has independently opened the name and acquired a second view.
     */
    sem_t ready_;

    /**
     * @brief Parent has unlinked and recreated the name before releasing the child.
     */
    sem_t resume_;

    /**
     * @brief Value carried exclusively by the first, now unnamed object.
     */
    unsigned payload_;
};

/**
 * @brief Creates a new empty object, checks descriptor flags and backs two pages.
 * @return Live close-on-exec descriptor.
 */
int Create() noexcept {
    const int   fd = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    struct stat info{};
    if (fd < 0 || fcntl(fd, F_GETFD) != FD_CLOEXEC || fstat(fd, &info) || info.st_size ||
        ftruncate(fd, 2 * kPage) || fstat(fd, &info) || info.st_size != 2 * kPage) {
        _exit(61);
    }
    return fd;
}

/**
 * @brief Bounds a handoff so a missing wake is reported as a test failure.
 * @param gate Semaphore shared at different virtual addresses.
 */
void Wait(sem_t& gate) noexcept {
    timespec deadline{};
    if (clock_gettime(CLOCK_MONOTONIC, &deadline)) {
        _exit(62);
    }
    deadline.tv_sec += 2;
    if (sem_clockwait(&gate, CLOCK_MONOTONIC, &deadline)) {
        _exit(63);
    }
}

/**
 * @brief Reopens the object by name without using the inherited mapping for the handoff.
 * @param inherited Parent's two-page view, kept occupied until the new view is established.
 */
[[noreturn]] void Reopen(unsigned char* inherited) noexcept {
    const int fd   = shm_open(kName, O_RDWR, 0);
    auto*     view = static_cast<Packet*>(mmap(nullptr, kPage, kAccess, MAP_SHARED, fd, kPage));
    if (fd < 0 || view == MAP_FAILED || view == reinterpret_cast<Packet*>(inherited + kPage) ||
        close(fd) || munmap(inherited, 2 * kPage) || view->payload_ != 41) {
        _exit(64);
    }
    if (sem_post(&view->ready_)) {
        _exit(65);
    }
    Wait(view->resume_);
    if (view->payload_ != 42) {
        _exit(66);
    }
    view->payload_ = 43;
    _exit(0);
}

/**
 * @brief Checks that open failure cannot publish a name or truncate an existing object.
 */
void Capacity() noexcept {
    const int  fd    = Create();
    const long limit = sysconf(_SC_OPEN_MAX);
    if (limit <= fd + 1 || pwrite(fd, "K", 1, 0) != 1) {
        _exit(79);
    }
    for (int slot = fd + 1; slot < limit; ++slot) {
        if (dup(fd) != slot) {
            _exit(80);
        }
    }

    constexpr char missing[] = "/not-created";
    if (shm_open(missing, O_RDWR | O_CREAT, 0600) != -1 || errno != EMFILE ||
        shm_open(kName, O_RDWR | O_TRUNC, 0) != -1 || errno != EMFILE) {
        _exit(81);
    }
    for (int slot = fd + 1; slot < limit; ++slot) {
        if (close(slot)) {
            _exit(82);
        }
    }

    char byte = 0;
    if (shm_unlink(missing) != -1 || errno != ENOENT || pread(fd, &byte, 1, 0) != 1 ||
        byte != 'K' || lseek(fd, 0, SEEK_END) != 2 * kPage) {
        _exit(83);
    }

#if defined(MINIOS_FOREGROUND_USER)
    /*
     * The new extent cannot fit in an eight MiB machine. Allocation must leave
     * both the old object and enough free frames for a subsequent small growth.
     */
    if (ftruncate(fd, 16 * 1024 * 1024) != -1 || errno != ENOMEM ||
        lseek(fd, 0, SEEK_END) != 2 * kPage || pread(fd, &byte, 1, 0) != 1 || byte != 'K' ||
        ftruncate(fd, 3 * kPage)) {
        _exit(84);
    }
#endif
    const int other = shm_open(kName, O_RDWR | O_TRUNC, 0);
    if (other < 0 || lseek(fd, 0, SEEK_END) != 0 || close(other) || close(fd) ||
        shm_unlink(kName)) {
        _exit(85);
    }
}

/**
 * @brief Checks mapping identity through close, unlink and reuse of the same name.
 */
void Recreate() noexcept {
    int   fd    = Create();
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, 2 * kPage, kAccess, MAP_SHARED, fd, 0));
    if (pages == MAP_FAILED || close(fd) ||
        shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600) != -1 || errno != EEXIST ||
        open(kName, O_RDONLY) != -1 || errno != ENOENT) {
        _exit(67);
    }

    auto& packet = *reinterpret_cast<Packet*>(pages + kPage);
    if (packet.payload_ || sem_init(&packet.ready_, 1, 0) || sem_init(&packet.resume_, 1, 0)) {
        _exit(68);
    }
    packet.payload_   = 41;
    const pid_t child = fork();
    if (!child) {
        Reopen(pages);
    }
    if (child < 0) {
        _exit(69);
    }

    Wait(packet.ready_);
    if (shm_unlink(kName) || shm_open(kName, O_RDONLY, 0) != -1 || errno != ENOENT) {
        _exit(70);
    }

    fd          = Create();
    auto* fresh = static_cast<Packet*>(mmap(nullptr, kPage, kAccess, MAP_SHARED, fd, kPage));
    if (fresh == MAP_FAILED || fresh->payload_ || close(fd) || shm_unlink(kName)) {
        _exit(71);
    }

    fresh->payload_ = 90;
    packet.payload_ = 42;
    int status      = -1;
    if (sem_post(&packet.resume_) || waitpid(child, &status, 0) != child || status ||
        packet.payload_ != 43 || fresh->payload_ != 90 || sem_destroy(&packet.ready_) ||
        sem_destroy(&packet.resume_) || munmap(fresh, kPage) || munmap(pages, 2 * kPage)) {
        _exit(72);
    }
}

/**
 * @brief Verifies descriptor coherence across page boundaries and view-specific write access.
 */
void Permissions() noexcept {
    const int fd       = Create();
    const int readOnly = shm_open(kName, O_RDONLY, 0);
    auto*     bytes =
        static_cast<unsigned char*>(mmap(nullptr, 2 * kPage, PROT_READ, MAP_SHARED, readOnly, 0));
    if (readOnly < 0 || bytes == MAP_FAILED ||
        mmap(nullptr, kPage, kAccess, MAP_SHARED, readOnly, 0) != MAP_FAILED || errno != EACCES ||
        mmap(nullptr, kPage, PROT_READ, MAP_SHARED, readOnly, 1) != MAP_FAILED || errno != EINVAL ||
        close(readOnly) || mprotect(bytes, 2 * kPage, kAccess) != -1 || errno != EACCES) {
        _exit(73);
    }

    if (pwrite(fd, "AB", 2, kPage - 1) != 2 || bytes[kPage - 1] != 'A' || bytes[kPage] != 'B') {
        _exit(74);
    }
    auto* copy = static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, MAP_PRIVATE, fd, kPage));
    if (copy == MAP_FAILED || *copy != 'B') {
        _exit(75);
    }
    *copy = 'C';
    char pair[2]{};
    if (pread(fd, pair, 2, kPage - 1) != 2 || pair[0] != 'A' || pair[1] != 'B' ||
        bytes[kPage] != 'B' || munmap(copy, kPage) || munmap(bytes, 2 * kPage)) {
        _exit(76);
    }

    if (ftruncate(fd, kPage) || ftruncate(fd, 2 * kPage) || pread(fd, pair, 2, kPage - 1) != 2 ||
        pair[0] != 'A' || pair[1] || shm_unlink(kName) || lseek(fd, 0, SEEK_END) != 2 * kPage ||
        close(fd)) {
        _exit(77);
    }
}

}  // namespace

/**
 * @brief Requires successful resource reuse before emitting the test marker.
 */
extern "C" [[noreturn]] void _start() noexcept {
    if (shm_open("relative", O_CREAT | O_RDWR, 0600) != -1 || errno != EINVAL ||
        shm_unlink("/nested/name") != -1 || errno != EINVAL || shm_unlink(kName) != -1 ||
        errno != ENOENT) {
        _exit(78);
    }
    Capacity();
    Permissions();
    for (unsigned pass = 0; pass < 3; ++pass) {
        Recreate();
    }
    _exit(50);
}
