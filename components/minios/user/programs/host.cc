/**
 * @file host.cc
 * @brief IPv4 DNS lookup through the standard user socket and file interfaces.
 */

#include "user/dns-wire.h"

#include "net/wire.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/time.h"
#include "user/program-io.h"

namespace {

using namespace XOS::MiniOS::User;

constexpr int      kDnsPort   = 53;
constexpr unsigned kServers   = 2;
constexpr unsigned kTimeoutMs = 1000;

/**
 * @brief Parses a complete dotted-decimal IPv4 address.
 * @param text NUL-terminated candidate.
 * @return Host-order address, or zero for invalid input.
 */
uint32_t ParseIpv4(const char* text) noexcept {
    uint32_t address = 0;
    for (unsigned part = 0; part < 4; ++part) {
        unsigned value  = 0;
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10 + static_cast<unsigned>(*text++ - '0');
            if (++digits > 3 || value > 255) {
                return 0;
            }
        }
        if (digits == 0 || *text != (part == 3 ? '\0' : '.')) {
            return 0;
        }
        ++text;
        address = address << 8 | value;
    }
    return address;
}

/**
 * @brief Parses a numeric resolver port.
 * @param text NUL-terminated decimal string.
 * @return Port in 1 through 65535, or zero on error.
 */
uint16_t ParsePort(const char* text) noexcept {
    unsigned value = 0;
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9') {
            return 0;
        }
        value = value * 10 + static_cast<unsigned>(*text - '0');
        if (value > 65535) {
            return 0;
        }
    }
    return static_cast<uint16_t>(value);
}

/**
 * @brief Reads up to two active IPv4 nameservers from resolv.conf.
 * @param servers Output resolver list, zeroed by the caller.
 */
void ReadResolvers(uint32_t (&servers)[kServers]) noexcept {
    const int file = open("/etc/resolv.conf", O_RDONLY);
    if (file < 0) {
        return;
    }
    char          text[256];
    const ssize_t size = read(file, text, sizeof(text) - 1);
    static_cast<void>(close(file));
    if (size <= 0) {
        return;
    }
    text[size] = '\0';

    unsigned count = 0;
    char*    line  = text;
    while (*line != '\0' && count < kServers) {
        char* next = line;
        while (*next != '\0' && *next != '\n') {
            ++next;
        }
        if (*next != '\0') {
            *next++ = '\0';
        }
        while (*line == ' ' || *line == '\t') {
            ++line;
        }
        constexpr char key[] = "nameserver";
        unsigned       index = 0;
        while (key[index] != '\0' && key[index] == line[index]) {
            ++index;
        }
        if (key[index] == '\0' && (line[index] == ' ' || line[index] == '\t')) {
            char* address = line + index;
            while (*address == ' ' || *address == '\t') {
                ++address;
            }
            char* end = address;
            while ((*end >= '0' && *end <= '9') || *end == '.') {
                ++end;
            }
            if (*end == '\0' || *end == ' ' || *end == '\t' || *end == '#') {
                *end                  = '\0';
                const uint32_t parsed = ParseIpv4(address);
                if (parsed != 0) {
                    servers[count++] = parsed;
                }
            }
        }
        line = next;
    }
}

/**
 * @brief Reads a monotonic time suitable for bounding a socket wait.
 * @return Clock value in milliseconds.
 */
uint64_t Milliseconds() noexcept {
    struct timespec time{};
    static_cast<void>(clock_gettime(CLOCK_MONOTONIC, &time));
    return static_cast<uint64_t>(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
}

/**
 * @brief Sends a question, waiting briefly for neighbor resolution when needed.
 * @param fd Open UDP descriptor.
 * @param server Remote resolver address.
 * @param query Encoded DNS question.
 * @param length Number of question bytes.
 * @return True when the packet has been accepted for transmission.
 */
bool SendQuestion(int fd, const sockaddr_in& server, const uint8_t* query, size_t length) noexcept {
    const uint64_t deadline = Milliseconds() + kTimeoutMs;
    do {
        const ssize_t sent = sendto(
            fd, query, length, 0, reinterpret_cast<const sockaddr*>(&server), sizeof(server));
        if (sent == static_cast<ssize_t>(length)) {
            return true;
        }
        if (sent >= 0 || (errno != EAGAIN && errno != EINTR)) {
            return false;
        }
        constexpr struct timespec retry{0, 50000000};
        static_cast<void>(nanosleep(&retry, nullptr));
    } while (Milliseconds() < deadline);
    return false;
}

/**
 * @brief Receives a matching DNS response without extending the deadline on unrelated input.
 * @param fd Open UDP descriptor.
 * @param server Peer to accept packets from.
 * @param id Expected query identifier.
 * @param name Canonical queried name.
 * @param addresses IPv4 address results.
 * @param count Number of returned addresses.
 * @return Parsed result, or FAILURE on timeout or I/O error.
 */
DnsResult WaitAnswer(
    int                fd,
    const sockaddr_in& server,
    uint16_t           id,
    const char*        name,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count) noexcept {
    const uint64_t deadline = Milliseconds() + kTimeoutMs;
    for (uint64_t now = Milliseconds(); now < deadline; now = Milliseconds()) {
        struct pollfd wait{fd, POLLIN, 0};
        const int     ready = poll(&wait, 1, static_cast<int>(deadline - now));
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0 || (wait.revents & POLLIN) == 0) {
            break;
        }

        uint8_t       response[1472];
        sockaddr_in   peer{};
        socklen_t     size   = sizeof(peer);
        const ssize_t length = recvfrom(
            fd,
            response,
            sizeof(response),
            MSG_DONTWAIT,
            reinterpret_cast<sockaddr*>(&peer),
            &size);
        if (length <= 0 || size != sizeof(peer) || peer.sin_family != AF_INET ||
            peer.sin_addr.s_addr != server.sin_addr.s_addr || peer.sin_port != server.sin_port) {
            continue;
        }
        const DnsResult result = ParseDnsAnswer(response, length, id, name, addresses, count);
        if (result != DnsResult::IGNORE) {
            return result;
        }
    }
    return DnsResult::FAILURE;
}

/**
 * @brief Waits for normal stream readiness before the shared absolute deadline.
 * @param fd Open TCP descriptor.
 * @param events Requested poll events.
 * @param deadline Absolute monotonic deadline in milliseconds.
 * @return True when I/O or an error can be observed without blocking.
 */
bool WaitStream(int fd, short events, uint64_t deadline) noexcept {
    for (uint64_t now = Milliseconds(); now < deadline; now = Milliseconds()) {
        struct pollfd wait{fd, events, 0};
        const int     status = poll(&wait, 1, static_cast<int>(deadline - now));
        if (status < 0 && errno == EINTR) {
            continue;
        }
        return status > 0 && (wait.revents & (events | POLLERR | POLLHUP)) != 0;
    }
    return false;
}

/**
 * @brief Transfers a complete length-framed DNS field over nonblocking TCP.
 * @param fd Connected descriptor.
 * @param bytes Destination for reads or source for writes.
 * @param size Exact number of bytes to transfer.
 * @param reading True for input, false for output.
 * @param deadline Shared absolute monotonic deadline in milliseconds.
 * @return True when the entire field was transferred.
 */
bool TransferStream(int fd, uint8_t* bytes, size_t size, bool reading, uint64_t deadline) noexcept {
    for (size_t position = 0; position < size;) {
        if (Milliseconds() >= deadline) {
            return false;
        }
        const ssize_t count = reading ? recv(fd, bytes + position, size - position, MSG_DONTWAIT)
                                      : send(fd, bytes + position, size - position, MSG_DONTWAIT);
        if (count > 0) {
            position += count;
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else if (
            count != -1 || errno != EAGAIN ||
            !WaitStream(fd, reading ? POLLIN : POLLOUT, deadline)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Confirms that a nonblocking TCP connection completed successfully.
 * @param fd Open stream socket.
 * @param server Resolver address.
 * @param deadline Absolute monotonic deadline in milliseconds.
 * @return True when the socket is connected.
 */
bool ConnectResolver(int fd, const sockaddr_in& server, uint64_t deadline) noexcept {
    if (connect(fd, reinterpret_cast<const sockaddr*>(&server), sizeof(server)) == 0) {
        return true;
    }
    if (errno != EINPROGRESS || !WaitStream(fd, POLLOUT, deadline)) {
        return false;
    }
    int       error;
    socklen_t length = sizeof(error);
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0;
}

/**
 * @brief Reads a complete size-bounded DNS response from an established resolver.
 * @param fd Connected resolver descriptor.
 * @param deadline Monotonic deadline in milliseconds for the whole request.
 * @param query Encoded DNS question retransmitted after UDP truncation.
 * @param size Number of encoded question bytes.
 * @param name Expected canonical question name.
 * @param addresses Output IPv4 addresses.
 * @param count Receives the address count.
 * @return Parsed reply, or FAILURE on a transport error.
 */
DnsResult ExchangeStream(
    int            fd,
    uint64_t       deadline,
    const uint8_t* query,
    size_t         size,
    const char*    name,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count) noexcept {
    using namespace XOS::MiniOS::Detail;

    uint8_t request[274];
    WriteBe16(request, static_cast<uint16_t>(size));
    for (size_t index = 0; index < size; ++index) {
        request[index + 2] = query[index];
    }
    uint8_t prefix[2];
    if (!TransferStream(fd, request, size + 2, false, deadline) ||
        !TransferStream(fd, prefix, sizeof(prefix), true, deadline)) {
        return DnsResult::FAILURE;
    }

    const uint16_t length = ReadBe16(prefix);
    uint8_t        response[4096];
    if (length > sizeof(response) || !TransferStream(fd, response, length, true, deadline)) {
        return DnsResult::FAILURE;
    }
    const DnsResult result =
        ParseDnsAnswer(response, length, ReadBe16(query), name, addresses, count);
    return result == DnsResult::IGNORE ? DnsResult::FAILURE : result;
}

/**
 * @brief Retries a truncated UDP answer on TCP within a separate deadline.
 * @param server Resolver endpoint used by the UDP query.
 * @param query Borrowed DNS question.
 * @param size Number of valid question bytes.
 * @param name Canonical question name.
 * @param addresses Output IPv4 addresses.
 * @param count Receives the number of addresses.
 * @return Validated answer classification or FAILURE.
 */
DnsResult QueryStream(
    const sockaddr_in& server,
    const uint8_t*     query,
    size_t             size,
    const char*        name,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count) noexcept {
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_TCP);
    if (fd < 0) {
        return DnsResult::FAILURE;
    }
    struct sigaction ignored{};
    ignored.sa_handler = SIG_IGN;
    static_cast<void>(sigaction(SIGPIPE, &ignored, nullptr));

    const uint64_t  deadline = Milliseconds() + 2000;
    const DnsResult result   = ConnectResolver(fd, server, deadline)
                                   ? ExchangeStream(fd, deadline, query, size, name, addresses, count)
                                   : DnsResult::FAILURE;
    static_cast<void>(close(fd));
    return result;
}

/**
 * @brief Formats one address as a dotted-decimal line.
 * @param address Result in host byte order.
 * @return True when the whole address was written.
 */
bool PrintAddress(uint32_t address) noexcept {
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (!PrintCount(STDOUT_FILENO, address >> shift & 0xff) ||
            !WriteAll(STDOUT_FILENO, shift == 0 ? "\n" : ".", 1)) {
            return false;
        }
    }
    return true;
}

}  // namespace

/**
 * @brief Resolves a hostname against the negotiated or explicitly selected DNS server.
 * @param argc Number of arguments.
 * @param argv Command-line strings.
 * @param envp Inherited environment, unused by this program.
 * @return Zero after printing A records, one on DNS failure, or two on invalid arguments.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    static_cast<void>(envp);
    if (argc < 2 || argc > 4) {
        static_cast<void>(Print(STDERR_FILENO, "usage: host NAME [SERVER [PORT]]\n"));
        return 2;
    }

    uint32_t       servers[kServers]{};
    const uint16_t port = argc == 4 ? ParsePort(argv[3]) : kDnsPort;
    if (argc >= 3) {
        servers[0] = ParseIpv4(argv[2]);
        if (servers[0] == 0 || port == 0) {
            static_cast<void>(Print(STDERR_FILENO, "host: invalid resolver address or port\n"));
            return 2;
        }
    } else {
        ReadResolvers(servers);
    }
    if (servers[0] == 0 && servers[1] == 0) {
        static_cast<void>(Print(STDERR_FILENO, "host: no IPv4 nameserver\n"));
        return 1;
    }

    uint16_t id;
    if (getentropy(&id, sizeof(id)) != 0) {
        static_cast<void>(Print(STDERR_FILENO, "host: cannot obtain DNS transaction ID\n"));
        return 1;
    }
    uint8_t      query[272];
    char         name[kDnsNameBytes];
    const size_t length = EncodeDnsQuery(argv[1], id, query, name);
    if (length == 0) {
        static_cast<void>(Print(STDERR_FILENO, "host: invalid hostname\n"));
        return 2;
    }
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        static_cast<void>(Print(STDERR_FILENO, "host: cannot open UDP socket\n"));
        return 1;
    }

    DnsResult result = DnsResult::FAILURE;
    uint32_t  addresses[kDnsAddresses];
    unsigned  count = 0;
    for (uint32_t address : servers) {
        const sockaddr_in server{AF_INET, htons(port), {htonl(address)}, {}};
        if (address != 0 && SendQuestion(fd, server, query, length)) {
            result = WaitAnswer(fd, server, id, name, addresses, count);
            if (result == DnsResult::TRUNCATED) {
                result = QueryStream(server, query, length, name, addresses, count);
            }
            if (result != DnsResult::FAILURE) {
                break;
            }
        }
    }
    static_cast<void>(close(fd));
    if (result == DnsResult::ANSWER) {
        for (unsigned index = 0; index < count; ++index) {
            if (!PrintAddress(addresses[index])) {
                return 1;
            }
        }
        return 0;
    }

    const char* message = "host: no usable DNS reply\n";
    if (result == DnsResult::NO_NAME) {
        message = "host: name does not exist\n";
    } else if (result == DnsResult::NO_ADDRESS) {
        message = "host: no IPv4 address\n";
    } else if (result == DnsResult::TRUNCATED) {
        message = "host: truncated TCP DNS reply\n";
    }
    static_cast<void>(Print(STDERR_FILENO, message));
    return 1;
}
