/**
 * @file thread-sockets.cc
 * @brief Verifies the native local socket ABI, descriptor lifetime and scheduler restarts.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/string.h"
#include "user/include/sys/select.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/un.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

constexpr int kFlags           = SOCK_CLOEXEC | SOCK_CLOFORK | SOCK_NONBLOCK;
constexpr int kDescriptorFlags = FD_CLOEXEC | FD_CLOFORK;

/**
 * @brief Validates a complete integer socket option.
 * @param fd Live socket.
 * @param option Read-only SOL_SOCKET option.
 * @param expected Required value for this endpoint.
 * @return True when the value and output size match.
 */
bool Option(int fd, int option, int expected) noexcept {
    int       value  = -1;
    socklen_t length = sizeof(value);
    return !getsockopt(fd, SOL_SOCKET, option, &value, &length) && length == sizeof(value) &&
           value == expected;
}

/**
 * @brief Verifies creation errors, fork exclusion and atomic recovery at the descriptor limit.
 */
void Lifetime() noexcept {
    int pair[]{-7, -8};
    if (socketpair(AF_INET, SOCK_STREAM, 0, pair) != -1 || errno != EAFNOSUPPORT ||
        socketpair(AF_UNIX, SOCK_STREAM, 1, pair) != -1 || errno != EPROTONOSUPPORT ||
        socketpair(AF_UNIX, SOCK_STREAM, 0, nullptr) != -1 || errno != EFAULT || pair[0] != -7 ||
        pair[1] != -8 || send(1, "x", 1, 0) != -1 || errno != ENOTSOCK ||
        send(-1, "x", 1, 0) != -1 || errno != EBADF) {
        _exit(100);
    }
    if (socketpair(AF_UNIX, SOCK_STREAM | kFlags, 0, pair) ||
        fcntl(pair[0], F_GETFD) != kDescriptorFlags ||
        fcntl(pair[1], F_GETFD) != kDescriptorFlags || !(fcntl(pair[1], F_GETFL) & O_NONBLOCK)) {
        _exit(101);
    }
    const auto child = fork();
    if (!child) {
        _exit(
            fcntl(pair[0], F_GETFD) == -1 && errno == EBADF && fcntl(pair[1], F_GETFD) == -1 &&
                    errno == EBADF
                ? 0
                : 1);
    }
    int  status = -1;
    char value{};
    if (child < 0 || waitpid(child, &status, 0) != child || status ||
        recv(pair[1], &value, 1, 0) != -1 || errno != EAGAIN) {
        _exit(102);
    }

    const long limit = sysconf(_SC_OPEN_MAX);
    for (int fd = pair[1] + 1; fd < limit - 1; ++fd) {
        if (dup(pair[1]) != fd) {
            _exit(103);
        }
    }
    int next[]{-7, -8};
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, next) != -1 || errno != EMFILE || next[0] != -7 ||
        next[1] != -8 || dup(pair[0]) != limit - 1) {
        _exit(104);
    }
    for (int fd = pair[0]; fd < limit; ++fd) {
        if (close(fd)) {
            _exit(105);
        }
    }
}

/**
 * @brief Exercises byte streams via file operations, readiness checks, peek and half-close.
 */
void Stream() noexcept {
    int   pair[2];
    char  text[] = "data";
    char  data[4]{};
    iovec output[]{
        {    text, 3},
        {text + 3, 1}
    };
    iovec input[]{
        {    data, 1},
        {data + 1, 3}
    };
    if (socketpair(AF_LOCAL, SOCK_STREAM, 0, pair) || writev(pair[0], output, 2) != 4 ||
        recv(pair[1], nullptr, 4, 0) != -1 || errno != EFAULT ||
        recv(pair[1], data, 4, MSG_PEEK) != 4 || memcmp(data, text, 4)) {
        _exit(106);
    }
    pollfd ready{pair[1], POLLIN, 0};
    if (poll(&ready, 1, 0) != 1 || !(ready.revents & POLLIN)) {
        _exit(107);
    }
#if MINIOS_MODULE_select
    fd_set set{};
    FD_SET(pair[1], &set);
    timeval zero{};
    if (select(pair[1] + 1, &set, nullptr, nullptr, &zero) != 1 || !FD_ISSET(pair[1], &set)) {
        _exit(108);
    }
#endif
    memset(data, 0, sizeof(data));
    if (readv(pair[1], input, 2) != 4 || memcmp(data, text, 4) || poll(&ready, 1, 0) ||
        shutdown(pair[0], SHUT_WR) || send(pair[0], text, 4, MSG_NOSIGNAL) != -1 ||
        errno != EPIPE || read(pair[1], data, 1) || sendto(pair[1], "a", 1, 0, nullptr, 0) != 1 ||
        recvfrom(pair[0], data, 1, 0, nullptr, nullptr) != 1 || *data != 'a' || close(pair[0]) ||
        close(pair[1])) {
        _exit(109);
    }
}

/**
 * @brief Checks truncation, empty records and preservation of the following packet.
 * @param type Datagram or sequenced-packet transport.
 */
void Records(int type) noexcept {
    int    pair[2];
    char   data[2]{};
    iovec  vector{data, sizeof(data)};
    msghdr message{};
    message.msg_iov    = &vector;
    message.msg_iovlen = -1;
    const int flags    = type == SOCK_SEQPACKET ? MSG_EOR : 0;
    if (socketpair(AF_UNIX, type, 0, pair) || sendmsg(pair[0], &message, 0) != -1 ||
        errno != EMSGSIZE || send(pair[0], "123", 3, flags) != 3 || send(pair[0], "", 0, flags) ||
        send(pair[0], "ok", 2, flags) != 2 ||
        recv(pair[1], data, sizeof(data), MSG_PEEK | MSG_TRUNC) != 3 || memcmp(data, "12", 2)) {
        _exit(110);
    }
    message.msg_iovlen = 1;
    if (recvmsg(pair[1], &message, 0) != 2 || !(message.msg_flags & MSG_TRUNC) ||
        memcmp(data, "12", 2) || recv(pair[1], data, 2, 0) || recvmsg(pair[1], &message, 0) != 2 ||
        message.msg_flags != flags || memcmp(data, "ok", 2) ||
        recv(pair[1], data, 1, MSG_DONTWAIT) != -1 || errno != EAGAIN || close(pair[0]) ||
        close(pair[1])) {
        _exit(111);
    }
}

/**
 * @brief Checks pathname lookup, accept rollback and independent status flags.
 * @param type Stream or sequenced-packet transport.
 */
void Listener(int type) noexcept {
    sockaddr_un      path{AF_UNIX, "/endpoint"};
    sockaddr_storage name{};
    auto*            address  = reinterpret_cast<sockaddr*>(&path);
    auto*            returned = reinterpret_cast<sockaddr*>(&name);
    const int        listener = socket(AF_UNIX, type | kFlags, 0);
    const int        peer     = socket(AF_UNIX, type, 0);
    struct stat      info{};
    socklen_t        length = sizeof(name);
    if (listener < 0 || peer < 0 || bind(listener, address, sizeof(path)) ||
        stat(path.sun_path, &info) || !S_ISSOCK(info.st_mode) ||
        !Option(listener, SO_ACCEPTCONN, 0) || listen(listener, SOMAXCONN) ||
        !Option(listener, SO_ACCEPTCONN, 1) || accept(listener, nullptr, nullptr) != -1 ||
        errno != EAGAIN || connect(peer, address, sizeof(path)) ||
        getpeername(peer, returned, &length) ||
        length != sizeof(path.sun_family) + sizeof("/endpoint") || memcmp(&name, &path, length)) {
        _exit(112);
    }
    if (accept4(listener, returned, nullptr, kFlags) != -1 || errno != EFAULT) {
        _exit(113);
    }
    const int connected = accept4(listener, returned, &length, kFlags);
    if (connected < 0 || !Option(connected, SO_ACCEPTCONN, 0) ||
        fcntl(connected, F_GETFD) != kDescriptorFlags ||
        !(fcntl(connected, F_GETFL) & O_NONBLOCK) || length != sizeof(name.ss_family) ||
        name.ss_family != AF_UNIX || write(peer, "x", 1) != 1) {
        _exit(114);
    }
    char value{};
    length = sizeof(name);
    if (getsockname(connected, returned, &length) || memcmp(&name, &path, length) ||
        read(connected, &value, 1) != 1 || value != 'x' || close(connected) || close(peer)) {
        _exit(115);
    }
    const int second = socket(AF_UNIX, type, 0);
    if (second < 0 || connect(second, address, sizeof(path))) {
        _exit(116);
    }
    const int accepted = accept(listener, nullptr, nullptr);
    if (accepted < 0 || fcntl(accepted, F_GETFD) || (fcntl(accepted, F_GETFL) & O_NONBLOCK) ||
        close(accepted) || close(second) || close(listener)) {
        _exit(117);
    }
    const int fresh = socket(AF_UNIX, type, 0);
    if (fresh < 0 || connect(fresh, address, sizeof(path)) != -1 || errno != ECONNREFUSED ||
        unlink(path.sun_path) || bind(fresh, address, sizeof(path)) || unlink(path.sun_path) ||
        close(fresh)) {
        _exit(118);
    }
}

/**
 * @brief Passes a pipe created after fork and tests rollback on bad rights and user buffers.
 */
void Rights() noexcept {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        _exit(124);
    }
    alignas(cmsghdr) unsigned char control[CMSG_SPACE(2 * sizeof(int))]{};
    char                           payload[] = "ab";
    iovec                          vectors[]{
        {    payload, 1},
        {payload + 1, 1}
    };
    msghdr message{};
    message.msg_iov        = vectors;
    message.msg_iovlen     = 2;
    message.msg_controllen = sizeof(control);
    const auto child       = fork();
    if (!child) {
        int channel[2];
        if (close(pair[0]) || pipe(channel) || write(channel[1], "ok", 2) != 2 ||
            close(channel[1])) {
            _exit(125);
        }
        message.msg_control = control;
        auto* item          = CMSG_FIRSTHDR(&message);
        item->cmsg_level    = SOL_SOCKET;
        item->cmsg_type     = SCM_RIGHTS;
        item->cmsg_len      = CMSG_LEN(2 * sizeof(int));
        int invalid[]{channel[0], -1};
        memcpy(CMSG_DATA(item), invalid, sizeof(invalid));
        if (sendmsg(pair[1], &message, 0) != -1 || errno != EBADF) {
            _exit(126);
        }
        item->cmsg_len         = CMSG_LEN(sizeof(int));
        message.msg_controllen = CMSG_SPACE(sizeof(int));
        if (sendmsg(pair[1], &message, 0) != 2 || sendmsg(pair[1], &message, 0) != 2 ||
            close(channel[0]) || close(pair[1])) {
            _exit(127);
        }
        _exit(0);
    }

    int status = -1;
    if (child < 0 || close(pair[1]) || waitpid(child, &status, 0) != child || status ||
        recvmsg(pair[0], &message, 0) != -1 || errno != EFAULT) {
        _exit(128);
    }
    memset(payload, 0, sizeof(payload));
    message.msg_control = control;
    if (recvmsg(pair[0], &message, MSG_CMSG_CLOEXEC | MSG_CMSG_CLOFORK) != 2 || message.msg_flags ||
        memcmp(payload, "ab", 2)) {
        _exit(129);
    }
    auto* item = CMSG_FIRSTHDR(&message);
    if (!item || CMSG_NXTHDR(&message, nullptr) != item || item->cmsg_level != SOL_SOCKET ||
        item->cmsg_type != SCM_RIGHTS || item->cmsg_len != CMSG_LEN(sizeof(int)) ||
        CMSG_NXTHDR(&message, item)) {
        _exit(130);
    }
    int fd = -1;
    memcpy(&fd, CMSG_DATA(item), sizeof(fd));
    if (fcntl(fd, F_GETFD) != kDescriptorFlags || read(fd, payload, 2) != 2 ||
        memcmp(payload, "ok", 2) || close(fd)) {
        _exit(131);
    }
    message.msg_controllen = 0;
    if (recvmsg(pair[0], &message, 0) != 2 || !(message.msg_flags & MSG_CTRUNC) ||
        message.msg_controllen || close(pair[0])) {
        _exit(132);
    }
}

/**
 * @brief Supplies the second half of a blocked MSG_WAITALL operation.
 * @param argument Descriptor of the transmitting endpoint.
 * @return Null on success or the original argument on error.
 */
void* Delayed(void* argument) noexcept {
    constexpr timespec delay{0, 3000000};
    if (nanosleep(&delay, nullptr) || send(*static_cast<int*>(argument), "cd", 2, 0) != 2) {
        return argument;
    }
    return nullptr;
}

/**
 * @brief Waits for data until another thread requests cancellation.
 * @param argument Receiving descriptor.
 * @return Original argument if cancellation was missed.
 */
void* Receive(void* argument) noexcept {
    char value{};
    recv(*static_cast<int*>(argument), &value, 1, 0);
    return argument;
}

/**
 * @brief Checks interrupted transfers, option sharing, deadlines and deferred cancellation.
 */
void Blocking() noexcept {
    int       pair[2];
    int       type{};
    socklen_t length = sizeof(type);
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) ||
        getsockopt(pair[1], SOL_SOCKET, SO_TYPE, &type, &length) || type != SOCK_STREAM ||
        length != sizeof(type) || getsockopt(pair[1], SOL_SOCKET, -1, &type, &length) != -1 ||
        errno != ENOPROTOOPT) {
        _exit(133);
    }
    char      data[4]{};
    pthread_t worker{};
    void*     result = nullptr;
    if (send(pair[0], "ab", 2, 0) != 2 || pthread_create(&worker, nullptr, Delayed, pair) ||
        recv(pair[1], data, 4, MSG_WAITALL) != 4 || memcmp(data, "abcd", 4) ||
        pthread_join(worker, &result) || result) {
        _exit(134);
    }

    const int         alias = dup(pair[1]);
    constexpr timeval timeout{0, 3000};
    constexpr timeval off{};
    timeval           value{};
    length = sizeof(value);
    if (alias < 0 || setsockopt(alias, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        getsockopt(pair[1], SOL_SOCKET, SO_RCVTIMEO, &value, &length) || length != sizeof(value) ||
        value.tv_sec || value.tv_usec != timeout.tv_usec || recv(pair[1], data, 1, 0) != -1 ||
        errno != EAGAIN) {
        _exit(135);
    }
    if (send(pair[0], "z", 1, 0) != 1 || recv(alias, data, 2, MSG_WAITALL) != 1 || *data != 'z' ||
        setsockopt(alias, SOL_SOCKET, SO_RCVTIMEO, &off, sizeof(off)) || close(alias)) {
        _exit(136);
    }

    constexpr timespec delay{0, 3000000};
    if (pthread_create(&worker, nullptr, Receive, pair + 1) || nanosleep(&delay, nullptr) ||
        pthread_cancel(worker) || pthread_join(worker, &result) || result != PTHREAD_CANCELED ||
        send(pair[0], "x", 1, 0) != 1 || recv(pair[1], data, 1, 0) != 1 || *data != 'x' ||
        close(pair[0]) || close(pair[1])) {
        _exit(137);
    }
}

/**
 * @brief Times complete flagged socket lifetimes with validated send and receive operations.
 */
void Measure() noexcept {
    timespec start{}, stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(141);
    }
    for (unsigned i = 0; i < 64; ++i) {
        char data[4]{};
        int  pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | kFlags, 0, pair) ||
            !Option(pair[0], SO_DOMAIN, AF_UNIX) || !Option(pair[1], SO_PROTOCOL, 0) ||
            !Option(pair[1], SO_ACCEPTCONN, 0) || fcntl(pair[0], F_GETFD) != kDescriptorFlags ||
            !(fcntl(pair[1], F_GETFL) & O_NONBLOCK) || recv(pair[1], data, 4, 0) != -1 ||
            errno != EAGAIN || send(pair[0], "data", 4, 0) != 4 || recv(pair[1], data, 4, 0) != 4 ||
            memcmp(data, "data", 4) || shutdown(pair[0], SHUT_WR) || recv(pair[1], data, 1, 0) ||
            close(pair[0]) || close(pair[1])) {
            _exit(142);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(143);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 64 || elapsed > UINT32_MAX) {
        _exit(122);
    }
    const auto average = static_cast<unsigned>(elapsed) / 64;
    char       text[]  = "sockets 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[8 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(123);
    }
}

}  // namespace

/**
 * @brief Runs the transport checks before publishing the native completion marker.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Lifetime();
    Stream();
    Records(SOCK_DGRAM);
    Records(SOCK_SEQPACKET);
    Listener(SOCK_STREAM);
    Listener(SOCK_SEQPACKET);
    Rights();
    Blocking();
    Measure();
    _exit(68);
}
