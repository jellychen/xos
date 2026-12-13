/**
 * @file tcp-check.cc
 * @brief Guest applications exercising POSIX stream sockets through EL0.
 */

#include "user/tcp-check.h"

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/netinet/in.h"
#include "user/include/pthread.h"
#include "user/include/poll.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::User {

namespace {

constexpr uint16_t kLoopPort   = 7011;
constexpr uint16_t kClosedPort = 7012;
constexpr uint16_t kEchoPort   = 7002;

/**
 * @brief Builds an IPv4 socket address for the test applications.
 * @param ip Host-order IPv4 address.
 * @param port Host-order port number.
 * @return Address ready for the POSIX socket interface.
 */
sockaddr_in Address(uint32_t ip, uint16_t port) noexcept {
    return {AF_INET, htons(port), {htonl(ip)}, {}};
}

/**
 * @brief Writes every byte despite partial stream writes.
 * @param file Connected descriptor.
 * @param bytes Readable payload.
 * @param length Number of bytes in payload.
 * @return True when all bytes were written.
 */
bool WriteAll(int file, const char* bytes, size_t length) noexcept {
    size_t sent = 0;
    while (sent < length) {
        const ssize_t count = write(file, bytes + sent, length - sent);
        if (count <= 0) {
            return false;
        }
        sent += count;
    }
    return true;
}

/**
 * @brief Opens a blocking listener.
 * @param target Local address to bind.
 * @return Descriptor or -1 after releasing a failed listener.
 */
int OpenListener(const sockaddr_in& target) noexcept {
    const int file  = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const int reuse = 1;
    if (file >= 0 && (setsockopt(file, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0 ||
                      bind(file, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) != 0 ||
                      listen(file, 4) != 0)) {
        static_cast<void>(close(file));
        return -1;
    }

    return file;
}

/**
 * @brief Accepts an incoming stream, echoing data until the sending half closes.
 * @param listener Open listening socket.
 * @return True when the accepted peer, byte stream and local shutdown were valid.
 */
bool EchoConnection(int listener) noexcept {
    pollfd pending{listener, POLLIN, 0};
    if (poll(&pending, 1, -1) != 1 || (pending.revents & POLLIN) == 0) {
        return false;
    }
    sockaddr_in peer{};
    socklen_t   length = sizeof(peer);
    const int   child  = accept(listener, reinterpret_cast<sockaddr*>(&peer), &length);
    if (child < 0) {
        return false;
    }
    bool ok = peer.sin_family == AF_INET && ntohs(peer.sin_port) != 0 && length == sizeof(peer);
    while (ok) {
        char          message[1019];
        const ssize_t count = read(child, message, sizeof(message));
        if (count == 0) {
            ok = shutdown(child, SHUT_WR) == 0;
            break;
        }
        ok = count > 0 && WriteAll(child, message, count);
    }
    return close(child) == 0 && ok;
}

/**
 * @brief Runs the server half on a separate thread.
 * @param argument Borrowed pointer to the listening descriptor.
 * @return The same pointer on success, null on failure.
 */
void* EchoWorker(void* argument) noexcept {
    const int listener = *static_cast<const int*>(argument);
    return EchoConnection(listener) ? argument : nullptr;
}

}  // namespace

/**
 * @brief Tests refused connections, active/passive open, partial I/O and orderly dual EOF.
 * @return True after the listener and accepted stream complete.
 */
bool CheckLoopbackTcp() noexcept {
    const sockaddr_in absent  = Address(INADDR_LOOPBACK, kClosedPort);
    const int         refused = socket(AF_INET, SOCK_STREAM, 0);
    if (refused < 0 ||
        connect(refused, reinterpret_cast<const sockaddr*>(&absent), sizeof(absent)) != -1 ||
        errno != ECONNREFUSED || close(refused) != 0) {
        return false;
    }

    const sockaddr_in destination = Address(INADDR_LOOPBACK, kLoopPort);
    int               listener    = OpenListener(destination);
    const int         client      = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0 || client < 0) {
        return false;
    }
    pthread_t worker;
    if (pthread_create(&worker, nullptr, EchoWorker, &listener) != 0 ||
        connect(client, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) !=
            0) {
        return false;
    }

    constexpr char request[] = "TCP across user threads";
    char           reply[sizeof(request)]{};
    if (recv(client, reply, sizeof(reply), MSG_DONTWAIT) != -1 || errno != EAGAIN ||
        send(client, request, sizeof(request), 0) != sizeof(request) ||
        shutdown(client, SHUT_WR) != 0) {
        return false;
    }
    size_t total = 0;
    while (total < sizeof(reply)) {
        const ssize_t count = recv(client, reply + total, sizeof(reply) - total, 0);
        if (count <= 0) {
            return false;
        }
        total += count;
    }
    char  extra;
    void* result = nullptr;
    return Detail::MatchesText(request, reply) && read(client, &extra, 1) == 0 &&
           pthread_join(worker, &result) == 0 && result == &listener && close(client) == 0 &&
           close(listener) == 0;
}

/**
 * @brief Runs the external TCP echo case on the forwarded QEMU guest port.
 * @return Exit status from the socket exchange.
 */
int RunTcpEcho() noexcept {
    const int listener = OpenListener(Address(INADDR_ANY, kEchoPort));
    if (listener < 0) {
        return 15;
    }

    constexpr char ready[] = "tcp echo ready on 7002\n";
    static_cast<void>(write(STDOUT_FILENO, ready, sizeof(ready) - 1));
    if (!EchoConnection(listener) || close(listener) != 0) {
        return 16;
    }

    constexpr char finished[] = "tcp echo finished\n";
    static_cast<void>(write(STDOUT_FILENO, finished, sizeof(finished) - 1));
    return 0;
}

/**
 * @brief Exercises an outbound connection and orderly shutdown against the QEMU host alias.
 * @param port Decimal host service port supplied by the shell.
 * @return Zero after the exchange, or a diagnostic exit value.
 */
int RunTcpConnect(const char* port) noexcept {
    uint32_t number = 0;
    for (; *port != '\0'; ++port) {
        if (*port < '0' || *port > '9') {
            return 17;
        }
        number = number * 10 + static_cast<uint32_t>(*port - '0');
        if (number > 65535) {
            return 17;
        }
    }
    if (number == 0) {
        return 17;
    }

    /*
     * This address is QEMU's host alias on the static user network.
     */
    const sockaddr_in endpoint = Address(0x0a000202, static_cast<uint16_t>(number));
    const int         stream   = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (stream < 0 ||
        connect(stream, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) != -1 ||
        errno != EINPROGRESS) {
        return 18;
    }
    pollfd    ready{stream, POLLOUT, 0};
    int       error  = 0;
    socklen_t length = sizeof(error);
    if (poll(&ready, 1, 4000) != 1 || (ready.revents & POLLOUT) == 0 ||
        getsockopt(stream, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || length != sizeof(error) ||
        error != 0 || fcntl(stream, F_SETFL, 0) != 0) {
        return 18;
    }

    constexpr char request[] = "MiniOS active open";
    if (!WriteAll(stream, request, sizeof(request) - 1) || shutdown(stream, SHUT_WR) != 0) {
        return 19;
    }

    constexpr char expected[] = "host response";
    char           response[sizeof(expected)]{};
    size_t         received = 0;
    while (received < sizeof(expected) - 1) {
        const ssize_t count = recv(stream, response + received, sizeof(expected) - 1 - received, 0);
        if (count <= 0) {
            return 20;
        }
        received += count;
    }
    char extra;
    if (!Detail::MatchesText(expected, response) || recv(stream, &extra, 1, 0) != 0 ||
        close(stream) != 0) {
        return 21;
    }

    constexpr char complete[] = "tcp active open finished\n";
    static_cast<void>(write(STDOUT_FILENO, complete, sizeof(complete) - 1));
    return 0;
}

}  // namespace XOS::MiniOS::User
