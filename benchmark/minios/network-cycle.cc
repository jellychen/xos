/**
 * @file network-cycle.cc
 * @brief Identical native and static runtime message and notification workloads.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/fcntl.h"
#include "user/include/mqueue.h"
#include "user/include/netinet/in.h"
#include "user/include/signal.h"
#include "user/include/sys/time.h"
#include "user/include/errno.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <sys/time.h>
#include <fcntl.h>
#include <mqueue.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

constinit int         g_client = -1;
constinit int         g_peer   = -1;
constinit sockaddr_in g_address{};
constinit mqd_t       g_queue = -1;
constinit sigset_t    g_blocked{};
constinit sigevent    g_event{};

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
 * @brief Times allocation, atomic flags, nonblocking receive, exact bytes, EOF and both closes.
 */
void FlaggedPair() noexcept {
    int  pair[2];
    char data[4]{};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, pair) ||
        !Option(pair[0], SO_DOMAIN, AF_UNIX) || !Option(pair[1], SO_PROTOCOL, 0) ||
        !Option(pair[1], SO_ACCEPTCONN, 0) || fcntl(pair[0], F_GETFD) != FD_CLOEXEC ||
        !(fcntl(pair[1], F_GETFL) & O_NONBLOCK) || recv(pair[1], data, sizeof(data), 0) != -1 ||
        errno != EAGAIN || send(pair[0], "data", 4, 0) != 4 ||
        recv(pair[1], data, sizeof(data), 0) != 4 || __builtin_memcmp(data, "data", 4) ||
        shutdown(pair[0], SHUT_WR) || recv(pair[1], data, 1, 0) || close(pair[0]) ||
        close(pair[1])) {
        _exit(128);
    }
}

template <bool Stream>
void Exchange() noexcept {
    char  bytes[] = "abcdEFGH";
    iovec out[]   = {
        {    bytes, 4},
        {bytes + 4, 4}
    };
    msghdr send{};
    send.msg_iov    = out;
    send.msg_iovlen = 2;
    if constexpr (!Stream) {
        send.msg_name    = &g_address;
        send.msg_namelen = sizeof(g_address);
    }
    char  data[8]{};
    iovec in[] = {
        {    data, 3},
        {data + 3, 5}
    };
    msghdr receive{};
    receive.msg_iov    = in;
    receive.msg_iovlen = 2;
    if (sendmsg(g_client, &send, MSG_NOSIGNAL) != 8 || recvmsg(g_peer, &receive, 0) != 8 ||
        receive.msg_flags || receive.msg_controllen) {
        _exit(113);
    }
    for (unsigned i = 0; i < 8; ++i) {
        if (data[i] != bytes[i]) {
            _exit(114);
        }
    }
}

/**
 * @brief Read one complete frame assembled from two stream writes.
 */
void WaitFrame() noexcept {
    char data[8]{};
    if (send(g_client, "ab", 2, 0) != 2 || send(g_client, "cdefgh", 6, 0) != 6 ||
        recv(g_peer, data, sizeof(data), MSG_WAITALL) != 8) {
        _exit(122);
    }
    for (unsigned i = 0; i < 8; ++i) {
        if (data[i] != 'a' + i) {
            _exit(123);
        }
    }
}

/**
 * @brief Compare socket configuration without charging a deliberate sleep as kernel work.
 */
void TimeoutOptions() noexcept {
    const timeval receive{1, 0}, sendLimit{2, 0};
    timeval       actual{};
    socklen_t     size = sizeof(actual);
    if (setsockopt(g_peer, SOL_SOCKET, SO_RCVTIMEO, &receive, sizeof(receive)) ||
        setsockopt(g_peer, SOL_SOCKET, SO_SNDTIMEO, &sendLimit, sizeof(sendLimit)) ||
        getsockopt(g_peer, SOL_SOCKET, SO_RCVTIMEO, &actual, &size) || size != sizeof(actual) ||
        actual.tv_sec != 1 || actual.tv_usec ||
        getsockopt(g_peer, SOL_SOCKET, SO_SNDTIMEO, &actual, &size) || size != sizeof(actual) ||
        actual.tv_sec != 2 || actual.tv_usec) {
        _exit(126);
    }
}

void Notify() noexcept {
    siginfo_t info{};
    timespec  zero{};
    char      byte = 0;
    if (mq_notify(g_queue, &g_event) || mq_send(g_queue, "z", 1, 0) ||
        sigtimedwait(&g_blocked, &info, &zero) != SIGUSR1 || info.si_code != SI_MESGQ ||
        info.si_value.sival_int != 37 || mq_receive(g_queue, &byte, 1, nullptr) != 1 ||
        byte != 'z') {
        _exit(115);
    }
}

/**
 * @brief Checks accepted TCP descriptor flags, transport identity, content and final close.
 */
void AcceptStream() noexcept {
    const int   client  = socket(AF_INET, SOCK_STREAM, 0);
    const auto* address = reinterpret_cast<const sockaddr*>(&g_address);
    if (client < 0 || connect(client, address, sizeof(g_address))) {
        _exit(129);
    }
    const int peer = accept4(g_peer, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    char      data{};
    if (peer < 0 || fcntl(peer, F_GETFD) != FD_CLOEXEC || !(fcntl(peer, F_GETFL) & O_NONBLOCK) ||
        !Option(peer, SO_DOMAIN, AF_INET) || !Option(peer, SO_PROTOCOL, IPPROTO_TCP) ||
        !Option(peer, SO_ACCEPTCONN, 0) || send(peer, "x", 1, 0) != 1 ||
        recv(client, &data, 1, 0) != 1 || data != 'x' || close(client) || close(peer)) {
        _exit(130);
    }
}

using MeasureBatches = void (*)(const char*, void (*)(), unsigned, unsigned);
using Measure        = void (*)(const char*, void (*)());

template <bool Stream>
void SocketBatch(Measure measure) noexcept {
    constexpr int type        = Stream ? SOCK_STREAM : SOCK_DGRAM;
    g_client                  = socket(AF_INET, type, 0);
    const int server          = socket(AF_INET, type, 0);
    g_address.sin_family      = AF_INET;
    g_address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    g_address.sin_port        = htons(Stream ? 24111 : 24112);
    auto* addr                = reinterpret_cast<sockaddr*>(&g_address);
    if (g_client < 0 || server < 0 || bind(server, addr, sizeof(g_address))) {
        _exit(116);
    }
    if constexpr (Stream) {
        if (listen(server, 2) || connect(g_client, addr, sizeof(g_address))) {
            _exit(117);
        }
        g_peer = accept(server, nullptr, nullptr);
        if (g_peer < 0) {
            _exit(118);
        }
    } else {
        g_peer = server;
    }
    measure(Stream ? "tcp-message-pair" : "udp-message-pair", Exchange<Stream>);
    if constexpr (Stream) {
        measure("tcp-waitall", WaitFrame);
    }
    if (close(g_peer) || close(g_client) || (Stream && close(server))) {
        _exit(119);
    }
}
}  // namespace

/**
 * @brief Runs the same socket and queue operations in both timing environments.
 * @param measure Callback for the default batch size.
 * @param batches Callback for operations with a smaller connection budget.
 */
extern "C" void MeasureNetwork(Measure measure, MeasureBatches batches) noexcept {
    SocketBatch<false>(measure);
    SocketBatch<true>(measure);

    g_peer             = socket(AF_INET, SOCK_STREAM, 0);
    g_address.sin_port = htons(24113);
    if (g_peer < 0 ||
        bind(g_peer, reinterpret_cast<const sockaddr*>(&g_address), sizeof(g_address)) ||
        listen(g_peer, 2) || !Option(g_peer, SO_ACCEPTCONN, 1)) {
        _exit(131);
    }
    batches("tcp-accept-flags", AcceptStream, 16, 16);
    if (close(g_peer)) {
        _exit(132);
    }

    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) {
        _exit(124);
    }
    g_client = pair[0];
    g_peer   = pair[1];
    measure("unix-flags-pair", FlaggedPair);
    measure("local-waitall", WaitFrame);
    measure("socket-timeouts", TimeoutOptions);

    const timeval brief{0, 3000};
    char          byte;
    if (setsockopt(g_peer, SOL_SOCKET, SO_RCVTIMEO, &brief, sizeof(brief)) ||
        recv(g_peer, &byte, 1, 0) != -1 || errno != EAGAIN) {
        _exit(127);
    }
    if (close(g_peer) || close(g_client)) {
        _exit(125);
    }

    sigset_t saved{};
    mq_attr  attr{};
    attr.mq_maxmsg  = 1;
    attr.mq_msgsize = 1;
    g_queue         = mq_open("/notice-bench", O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
    if (g_queue < 0 || mq_unlink("/notice-bench") || sigemptyset(&g_blocked) ||
        sigaddset(&g_blocked, SIGUSR1) || sigprocmask(SIG_BLOCK, &g_blocked, &saved)) {
        _exit(120);
    }
    g_event.sigev_notify          = SIGEV_SIGNAL;
    g_event.sigev_signo           = SIGUSR1;
    g_event.sigev_value.sival_int = 37;
    measure("mq-signal-pair", Notify);
    if (mq_close(g_queue) || sigprocmask(SIG_SETMASK, &saved, nullptr)) {
        _exit(121);
    }
}
