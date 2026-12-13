/**
 * @file thread-pipe.cc
 * @brief Native pipe inheritance, atomic writes and competing blocking consumers.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/*
 * Shared source page, competing reader endpoint and start handshake.
 */
char     g_page[PIPE_BUF];
int      g_reader;
unsigned g_started;

/**
 * @brief Leaves one free descriptor and checks both the table and the output pair on EMFILE.
 */
void Capacity() noexcept {
    const long limit = sysconf(_SC_OPEN_MAX);
    const int  first = dup(STDOUT_FILENO);
    if (first < 0 || limit <= first + 2) {
        _exit(77);
    }
    for (int fd = first + 1; fd < limit - 1; ++fd) {
        if (dup(first) != fd) {
            _exit(78);
        }
    }

    int ends[] = {87, 88};
    if (pipe(ends) != -1 || errno != EMFILE || ends[0] != 87 || ends[1] != 88 ||
        dup(first) != limit - 1 || dup(first) != -1 || errno != EMFILE) {
        _exit(79);
    }
    if (close(first) || close(first + 1) || pipe(ends) || ends[0] != first ||
        ends[1] != first + 1) {
        _exit(80);
    }
    for (int fd = first; fd < limit; ++fd) {
        if (close(fd)) {
            _exit(81);
        }
    }
}

/**
 * @brief Checks descriptor transaction rollback and atomic gathered writes.
 */
void AtomicWrite() noexcept {
    int ends[] = {73, 74};
    if (pipe2(ends, O_APPEND) != -1 || errno != EINVAL || ends[0] != 73 || ends[1] != 74) {
        _exit(51);
    }
    if (pipe2(ends, O_CLOEXEC | O_NONBLOCK | O_CLOFORK)) {
        _exit(52);
    }
    for (int fd : ends) {
        struct stat info{};
        if (fcntl(fd, F_GETFD) != (FD_CLOEXEC | FD_CLOFORK) || !(fcntl(fd, F_GETFL) & O_NONBLOCK) ||
            fstat(fd, &info) || !S_ISFIFO(info.st_mode)) {
            _exit(53);
        }
    }
    char byte = 0;
    if (read(ends[0], &byte, 1) != -1 || errno != EAGAIN || lseek(ends[0], 0, SEEK_SET) != -1 ||
        errno != ESPIPE) {
        _exit(54);
    }
    unsigned pages = 0;
    while (write(ends[1], g_page, sizeof(g_page)) == PIPE_BUF) {
        if (++pages > 256) {
            _exit(55);
        }
    }
    if (!pages || errno != EAGAIN || read(ends[0], &byte, 1) != 1) {
        _exit(56);
    }
    char  pair[]  = {'A', 'B'};
    iovec parts[] = {
        {    pair, 1},
        {pair + 1, 1}
    };
    if (writev(ends[1], parts, 2) != -1 || errno != EAGAIN || read(ends[0], &byte, 1) != 1 ||
        writev(ends[1], parts, 2) != 2) {
        _exit(57);
    }
    for (unsigned i = 0; i < pages; ++i) {
        const int length = i ? PIPE_BUF : PIPE_BUF - 2;
        if (read(ends[0], g_page, length) != length) {
            _exit(58);
        }
    }
    pair[0] = pair[1] = 0;
    if (readv(ends[0], parts, 2) != 2 || pair[0] != 'A' || pair[1] != 'B' || close(ends[1]) ||
        read(ends[0], &byte, 1) || close(ends[0])) {
        _exit(59);
    }
}

/**
 * @brief Reads through EOF before collecting a child that leaves its writer open.
 */
void Inheritance() noexcept {
    int hidden[2];
    int ends[2];
    if (pipe2(hidden, O_CLOFORK) || pipe(ends)) {
        _exit(60);
    }
    const auto pid = fork();
    if (!pid) {
        if (fcntl(hidden[0], F_GETFD) != -1 || errno != EBADF || fcntl(hidden[1], F_GETFD) != -1 ||
            errno != EBADF || close(ends[0]) || write(ends[1], "x", 1) != 1) {
            _exit(61);
        }
        _exit(0);
    }
    pollfd watch{ends[0], POLLIN, 0};
    char   byte   = 0;
    int    status = -1;
    if (pid < 0 || close(ends[1]) || poll(&watch, 1, -1) != 1 || !(watch.revents & POLLIN) ||
        read(ends[0], &byte, 1) != 1 || byte != 'x' || read(ends[0], &byte, 1) != 0 ||
        poll(&watch, 1, 0) != 1 || !(watch.revents & POLLHUP) || waitpid(pid, &status, 0) != pid ||
        status || close(ends[0]) || close(hidden[0]) || close(hidden[1])) {
        _exit(62);
    }
}

/**
 * @brief Parks a full-pipe writer until a child frees one atomic record.
 */
void Backpressure() noexcept {
    int ends[2];
    if (pipe2(ends, O_NONBLOCK)) {
        _exit(70);
    }
    unsigned pages = 0;
    while (write(ends[1], g_page, PIPE_BUF) == PIPE_BUF) {
        if (++pages > 256) {
            _exit(71);
        }
    }
    if (!pages || errno != EAGAIN || fcntl(ends[1], F_SETFL, 0)) {
        _exit(72);
    }
    const auto pid = fork();
    if (!pid) {
        if (close(ends[1]) || fcntl(ends[0], F_SETFL, 0)) {
            _exit(73);
        }
        for (unsigned i = 0; i < pages; ++i) {
            if (read(ends[0], g_page, PIPE_BUF) != PIPE_BUF) {
                _exit(74);
            }
        }
        char record[2]{};
        _exit(read(ends[0], record, 2) == 2 && record[0] == 'a' && record[1] == 'b' ? 0 : 75);
    }
    char  data[]  = {'a', 'b'};
    iovec parts[] = {
        {    data, 1},
        {data + 1, 1}
    };
    int status = -1;
    if (pid < 0 || close(ends[0]) || writev(ends[1], parts, 2) != 2 || close(ends[1]) ||
        waitpid(pid, &status, 0) != pid || status) {
        _exit(76);
    }
}

/**
 * @brief Blocks until the sole byte arrives or the last writer closes.
 * @param token Non-null token returned for a successful read.
 * @return The supplied token for data or null for EOF.
 */
void* Consume(void* token) noexcept {
    char byte = 0;
    __atomic_fetch_add(&g_started, 1u, __ATOMIC_RELEASE);
    const auto result = read(g_reader, &byte, 1);
    if (result < 0 || (result && byte != 'y')) {
        _exit(63);
    }
    return result ? token : nullptr;
}

/**
 * @brief Ensures a losing reader can sleep again until the final duplicate closes.
 */
void Competition() noexcept {
    int       ends[2];
    pthread_t readers[2];
    if (pipe(ends)) {
        _exit(64);
    }
    g_reader        = ends[0];
    const int alias = dup(ends[1]);
    if (alias < 0 || close(ends[1])) {
        _exit(65);
    }
    for (auto& reader : readers) {
        if (pthread_create(&reader, nullptr, Consume, &g_reader)) {
            _exit(66);
        }
    }
    while (__atomic_load_n(&g_started, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    if (write(alias, "y", 1) != 1 || sched_yield() || close(alias)) {
        _exit(67);
    }
    unsigned received = 0;
    for (auto reader : readers) {
        void* result = nullptr;
        if (pthread_join(reader, &result)) {
            _exit(68);
        }
        received += result == &g_reader;
    }
    if (received != 1 || close(g_reader)) {
        _exit(69);
    }
}

/**
 * @brief Cancels an empty-pipe read and checks that the next byte remains available.
 */
void Cancellation() noexcept {
    int ends[2];
    if (pipe(ends)) {
        _exit(82);
    }
    g_reader = ends[0];
    __atomic_store_n(&g_started, 0u, __ATOMIC_RELAXED);
    pthread_t reader{};
    if (pthread_create(&reader, nullptr, Consume, &g_reader)) {
        _exit(83);
    }
    while (!__atomic_load_n(&g_started, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    void* result = nullptr;
    if (sched_yield() || pthread_cancel(reader) || pthread_join(reader, &result) ||
        result != PTHREAD_CANCELED) {
        _exit(84);
    }
    char byte = 0;
    if (write(ends[1], "z", 1) != 1 || read(ends[0], &byte, 1) != 1 || byte != 'z' ||
        close(ends[1]) || close(ends[0])) {
        _exit(85);
    }
}

}  // namespace

/**
 * @brief Emits the success marker after all pipe operations complete.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Capacity();
    AtomicWrite();
    Inheritance();
    Backpressure();
    Competition();
    Cancellation();
    _exit(45);
}
