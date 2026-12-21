/**
 * @file net-posix.cc
 * @brief Independent native message, resolver and notification regression.
 */

#include "kernel/text.h"
#include "net/wire.h"
#include "user/dns-client.h"
#include "user/include/arpa/inet.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netdb.h"
#include "user/include/mqueue.h"
#include "user/include/signal.h"
#include "user/include/sys/time.h"
#include "user/include/sys/wait.h"
#include "user/program-io.h"

/*
 * Only replace configuration discovery. All wire and socket code comes from the library.
 */
namespace XOS::MiniOS::User {

void ReadResolvers(uint32_t (&servers)[kServers]) noexcept {
    servers[0] = INADDR_LOOPBACK;
}
}  // namespace XOS::MiniOS::User

namespace {

using namespace XOS::MiniOS::User;
using XOS::MiniOS::Detail::MatchesText;

void Check(bool ok, unsigned line = __builtin_LINE()) noexcept {
    if (!ok) {
        static_cast<void>(Print(2, "net failure "));
        static_cast<void>(PrintCount(2, line));
        static_cast<void>(Print(2, "\n"));
        _exit(1);
    }
}

uint64_t Now() noexcept {
    timespec t{};
    Check(!clock_gettime(CLOCK_MONOTONIC, &t));
    return t.tv_sec * 1000000000ull + t.tv_nsec;
}

void Batch(auto run) noexcept {
    for (int i = 0; i < 5; ++i) {
        const auto start = Now();
        for (int j = 0; j < 64; ++j) {
            run();
        }
        const auto elapsed = Now() - start;
        Check(elapsed && elapsed < UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
    }
}

void FormatAddresses() noexcept {
    auto roundtrip = [](int family, const char* source, const char* expected) {
        uint8_t address[16];
        char    text[INET6_ADDRSTRLEN];
        Check(inet_pton(family, source, address) == 1);
        Check(
            inet_ntop(family, address, text, sizeof(text)) == text && MatchesText(text, expected));
        unsigned n = 0;
        while (text[n]) {
            ++n;
        }
        text[0] = '!';
        Check(!inet_ntop(family, address, text, n) && errno == ENOSPC && text[0] == '!');
        Check(inet_ntop(family, address, text, n + 1) && MatchesText(text, expected));
    };
    roundtrip(AF_INET, "255.255.255.255", "255.255.255.255");
    roundtrip(AF_INET6, "::", "::");
    roundtrip(AF_INET6, "::1", "::1");
    roundtrip(AF_INET6, "2001:DB8::", "2001:db8::");
    roundtrip(AF_INET6, "1:0:0:2:0:0:3:4", "1::2:0:0:3:4");
    roundtrip(AF_INET6, "::ffff:192.0.2.1", "::ffff:192.0.2.1");
    roundtrip(
        AF_INET6,
        "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff",
        "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff");
}

constexpr unsigned kQueries = 8;

/**
 * @brief Serve edge.test as a compressed alias of dual.test over loopback.
 */
void Reply(int fd, unsigned kind, unsigned status = 0) noexcept {
    using namespace XOS::MiniOS::Detail;
    uint8_t     packet[256]{};
    sockaddr_in peer{};
    socklen_t   size    = sizeof(peer);
    auto*       address = reinterpret_cast<sockaddr*>(&peer);
    Check(recvfrom(fd, packet, sizeof(packet), 0, address, &size) == 27);
    Check(ReadBe16(packet + 23) == kind && ReadBe16(packet + 25) == 1);
    WriteBe16(packet + 2, 0x8180 | (status & 15));
    unsigned end = 27;
    if (!status) {
        WriteBe16(packet + 6, 4);
        constexpr uint8_t alias[] = {
            0xc0, 12, 0, 5, 0, 1, 0, 0, 0, 30, 0, 7, 4, 'e', 'd', 'g', 'e', 0xc0, 17};
        __builtin_memcpy(packet + end, alias, sizeof(alias));
        end += sizeof(alias);
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned length = kind == 1 ? 4 : 16;
            WriteBe16(packet + end, 0xc000 | 39);
            WriteBe16(packet + end + 2, kind);
            WriteBe16(packet + end + 4, 1);
            WriteBe16(packet + end + 10, length);
            end += 12;
            packet[end]              = kind == 1 ? 192 : 0x20;
            packet[end + 1]          = kind == 1 ? 0 : 1;
            packet[end + length - 1] = i == 2 ? 2 : 1;
            end += length;
        }
    }
    Check(sendto(fd, packet, end, 0, address, size) == static_cast<ssize_t>(end));
}

/**
 * @brief Check reverse questions independently of the library wire encoder.
 */
void PointerReply(
    int         fd,
    const char* expected,
    unsigned    status    = 0,
    bool        malformed = false) noexcept {
    using namespace XOS::MiniOS::Detail;
    uint8_t     packet[256]{};
    sockaddr_in peer{};
    socklen_t   length   = sizeof(peer);
    auto*       address  = reinterpret_cast<sockaddr*>(&peer);
    const auto  received = recvfrom(fd, packet, sizeof(packet), 0, address, &length);
    Check(received > 16 && received < 128);
    unsigned offset = 12;
    while (*expected) {
        unsigned n = packet[offset++];
        Check(n && n <= 63 && offset + n < received);
        while (n--) {
            Check(*expected && *expected++ == packet[offset++]);
        }
        if (*expected) {
            Check(*expected++ == '.');
        }
    }
    Check(!packet[offset++] && offset + 4 == received && ReadBe32(packet + offset) == 0x000c0001);
    unsigned end = received;
    WriteBe16(packet + 2, 0x8180 | status);
    if (!status) {
        /*
         * A CNAME leads to alias.test. The PTR target reuses its second label.
         */
        constexpr uint8_t alias[] = {0xc0, 12,  0,   5,   0,   1,   0, 0,   0,   20,  0,   12,
                                     5,    'a', 'l', 'i', 'a', 's', 4, 't', 'e', 's', 't', 0};
        WriteBe16(packet + 6, 2);
        __builtin_memcpy(packet + end, alias, sizeof(alias));
        end += sizeof(alias);
        WriteBe16(packet + end, 0xc000 | (received + 12));
        WriteBe16(packet + end + 2, 12);
        WriteBe16(packet + end + 4, 1);
        WriteBe16(packet + end + 10, 7);
        packet[end + 12] = 4;
        __builtin_memcpy(packet + end + 13, "Node", 4);
        WriteBe16(packet + end + 17, 0xc000 | (received + 18));
        if (malformed) {
            /*
             * An incomplete PTR must be ignored even when the CNAME was valid.
             */
            WriteBe16(packet + end + 10, 6);
            Check(
                sendto(fd, packet, end + 19, 0, address, length) == static_cast<ssize_t>(end + 19));
            WriteBe16(packet + end + 10, 7);
        }
        end += 19;
    }
    Check(sendto(fd, packet, end, 0, address, length) == static_cast<ssize_t>(end));
}

void ServeReverse(int fd) noexcept {
    constexpr char v4[] = "42.2.0.192.in-addr.arpa";
    constexpr char v6[] =
        "a.b.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.8.b.d.0.1.0.0.2.ip6.arpa";
    PointerReply(fd, v4, 3);
    PointerReply(fd, v4, 3);
    PointerReply(fd, v4, 2);
    PointerReply(fd, v4, 0, true);
    for (unsigned i = 0; i < 5 * kQueries; ++i) {
        PointerReply(fd, v4);
        PointerReply(fd, v6);
    }
}

void ReverseLookup() noexcept {
    sockaddr_in  four{AF_INET, htons(443), {htonl(0xc000022a)}, {}};
    sockaddr_in6 six{AF_INET6, htons(123), 0, {}, 0};
    auto*        v4         = reinterpret_cast<sockaddr*>(&four);
    auto*        v6         = reinterpret_cast<sockaddr*>(&six);
    char         name[64]   = "saved";
    char         service[8] = "saved";
    Check(getnameinfo(v4, sizeof(four), name, 1, service, 8, NI_NUMERICHOST) == EAI_OVERFLOW);
    Check(getnameinfo(v4, sizeof(four), name, 64, service, 5, 0) == EAI_OVERFLOW);
    Check(MatchesText(name, "saved") && MatchesText(service, "saved"));
    Check(getnameinfo(v4, sizeof(four) - 1, name, 64, nullptr, 0, 0) == EAI_FAMILY);
    Check(getnameinfo(v4, sizeof(four), nullptr, 0, nullptr, 0, 0) == EAI_NONAME);
    Check(getnameinfo(v4, sizeof(four), name, 64, nullptr, 0, 256) == EAI_BADFLAGS);
    Check(
        !getnameinfo(v4, sizeof(four), nullptr, 0, service, 6, 0) && MatchesText(service, "https"));
    Check(
        !getnameinfo(v4, sizeof(four), name, 11, service, 4, NI_NUMERICHOST | NI_NUMERICSERV) &&
        MatchesText(name, "192.0.2.42") && MatchesText(service, "443"));
    Check(!getnameinfo(v6, sizeof(six), nullptr, 0, service, 8, 0) && MatchesText(service, "123"));
    Check(inet_pton(AF_INET6, "fe80::1", &six.sin6_addr) == 1);
    six.sin6_scope_id = 4294967295u;
    Check(
        !getnameinfo(v6, sizeof(six), name, 64, service, 8, NI_NUMERICHOST | NI_DGRAM) &&
        MatchesText(name, "fe80::1%4294967295") && MatchesText(service, "ntp"));
    addrinfo hints{};
    hints.ai_family   = AF_INET6;
    hints.ai_flags    = AI_NUMERICHOST;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* list    = nullptr;
    Check(!getaddrinfo(name, service, &hints, &list) && list && !list->ai_next);
    const auto* decoded = reinterpret_cast<const sockaddr_in6*>(list->ai_addr);
    Check(
        decoded->sin6_scope_id == UINT32_MAX && decoded->sin6_port == six.sin6_port &&
        decoded->sin6_addr.s6_addr[15] == 1);
    freeaddrinfo(list);
    Check(getaddrinfo("fe80::1%4294967296", nullptr, &hints, &list) == EAI_NONAME && !list);
    Check(getaddrinfo("fe80::1%", nullptr, &hints, &list) == EAI_NONAME && !list);
    Check(getaddrinfo("fe80::1%-1", nullptr, &hints, &list) == EAI_NONAME && !list);
    Check(!inet_pton(AF_INET6, "fe80::1%1", &six.sin6_addr));
    six.sin6_scope_id = 0;
    six.sin6_addr     = in6addr_loopback;
    Check(
        !getnameinfo(v6, sizeof(six), name, 64, nullptr, 0, NI_NAMEREQD | NI_NOFQDN) &&
        MatchesText(name, "localhost"));
    Check(
        !getnameinfo(v4, sizeof(four), name, 64, nullptr, 0, 0) && MatchesText(name, "192.0.2.42"));
    Check(getnameinfo(v4, sizeof(four), name, 64, nullptr, 0, NI_NAMEREQD) == EAI_NONAME);
    Check(getnameinfo(v4, sizeof(four), name, 64, nullptr, 0, NI_NAMEREQD) == EAI_AGAIN);
    Check(inet_pton(AF_INET6, "::ffff:192.0.2.42", &six.sin6_addr) == 1);
    Check(
        !getnameinfo(v6, sizeof(six), name, 64, nullptr, 0, NI_NAMEREQD) &&
        MatchesText(name, "node.test"));
    Check(inet_pton(AF_INET6, "2001:db8::ba", &six.sin6_addr) == 1);
    for (unsigned i = 0; i < 5; ++i) {
        const auto start = Now();
        for (unsigned j = 0; j < kQueries; ++j) {
            Check(
                !getnameinfo(v4, sizeof(four), name, 64, service, 8, NI_NAMEREQD) &&
                MatchesText(name, "node.test") && MatchesText(service, "https"));
            Check(
                !getnameinfo(v6, sizeof(six), name, 64, service, 8, NI_NAMEREQD | NI_DGRAM) &&
                MatchesText(name, "node.test") && MatchesText(service, "ntp"));
        }
        const auto elapsed = Now() - start;
        Check(elapsed && elapsed < UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
    }
}

void DnsLookup() noexcept {
    const int   fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in endpoint{AF_INET, htons(kDnsPort), {htonl(INADDR_LOOPBACK)}, {}};
    Check(fd >= 0 && !bind(fd, reinterpret_cast<sockaddr*>(&endpoint), sizeof(endpoint)));
    const auto child = fork();
    if (!child) {
        Reply(fd, 28);
        Reply(fd, 28);
        Reply(fd, 28, 16);
        Reply(fd, 1);
        Reply(fd, 28);
        Reply(fd, 1);
        Reply(fd, 1, 16);  // NOERROR with no A records
        Reply(fd, 28);
        Reply(fd, 1);
        Reply(fd, 28, 2);
        Reply(fd, 1, 3);
        for (unsigned i = 0; i < 5 * kQueries; ++i) {
            Reply(fd, 1);
            Reply(fd, 28);
        }
        ServeReverse(fd);
        _exit(0);
    }
    Check(child > 0 && !close(fd));
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_CANONNAME;
    auto lookup       = [&](bool v4, bool v6) {
        addrinfo* list = nullptr;
        Check(!getaddrinfo("Dual.test.", "https", &hints, &list));
        Check(list && MatchesText(list->ai_canonname, "edge.test"));
        auto* next   = list;
        auto  verify = [&](int family, const char* expected) {
            Check(next && next->ai_family == family && (next == list || !next->ai_canonname));
            char  text[INET6_ADDRSTRLEN];
            auto* bytes =
                family == AF_INET
                    ? static_cast<void*>(&reinterpret_cast<sockaddr_in*>(next->ai_addr)->sin_addr)
                    : static_cast<void*>(
                          &reinterpret_cast<sockaddr_in6*>(next->ai_addr)->sin6_addr);
            Check(inet_ntop(family, bytes, text, sizeof(text)) && MatchesText(text, expected));
            next = next->ai_next;
        };
        if (v4 && hints.ai_family != AF_INET6) {
            verify(AF_INET, "192.0.0.1");
            verify(AF_INET, "192.0.0.2");
        }
        if (v6) {
            verify(AF_INET6, "2001::1");
            verify(AF_INET6, "2001::2");
        }
        if (v4 && hints.ai_family == AF_INET6) {
            verify(AF_INET6, "::ffff:192.0.0.1");
            verify(AF_INET6, "::ffff:192.0.0.2");
        }
        Check(!next);
        freeaddrinfo(list);
    };
    hints.ai_family = AF_INET6;
    lookup(false, true);
    hints.ai_flags |= AI_V4MAPPED;
    lookup(false, true);
    lookup(true, false);
    hints.ai_flags |= AI_ALL;
    lookup(true, true);
    hints.ai_flags  = AI_CANONNAME;
    hints.ai_family = AF_UNSPEC;
    lookup(false, true);
    lookup(true, false);
    addrinfo* result = nullptr;
    Check(getaddrinfo("dual.test", "https", &hints, &result) == EAI_NONAME && !result);
    for (int i = 0; i < 5; ++i) {
        const auto start = Now();
        for (unsigned j = 0; j < kQueries; ++j) {
            lookup(true, true);
        }
        const auto elapsed = Now() - start;
        Check(elapsed && elapsed < UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
    }
    ReverseLookup();
    int status = -1;
    Check(waitpid(child, &status, 0) == child && !status);
}

void Databases() noexcept {
    auto* domain = getservbyname("domain", "udp");
    auto* stream = getservbyport(htons(53), nullptr);
    Check(
        domain && domain->s_port == htons(53) && MatchesText(domain->s_proto, "udp") &&
        domain->s_aliases && !*domain->s_aliases);
    Check(stream && MatchesText(stream->s_proto, "tcp") && MatchesText(stream->s_name, "domain"));
    Check(!getservbyname("ntp", "tcp") && !getservbyport(htons(443), "udp"));
    Check(!getservbyname("unknown", nullptr) && !getservbyport(-1, nullptr));
    auto* https = getservbyname("https", nullptr);
    Check(https && https->s_port == htons(443));
    auto* tcp   = getprotobyname("tcp");
    auto* udp   = getprotobynumber(IPPROTO_UDP);
    auto* alias = getprotobyname("icmpv6");
    Check(tcp && tcp->p_proto == IPPROTO_TCP && udp && MatchesText(udp->p_name, "udp"));
    Check(alias && alias->p_proto == IPPROTO_ICMPV6 && MatchesText(alias->p_name, "ipv6-icmp"));
    Check(!getprotobynumber(-1) && !getprotobyname("missing"));
}

void Resolve() noexcept {
    addrinfo hints{};
    hints.ai_flags = AI_CANONNAME;
    addrinfo* list = nullptr;
    Check(!getaddrinfo("localhost", "domain", &hints, &list));
    Check(list && MatchesText(list->ai_canonname, "localhost"));
    unsigned found = 0;
    for (auto* p = list; p; p = p->ai_next) {
        Check(p == list || !p->ai_canonname);
        Check(p->ai_addr->sa_family == p->ai_family);
        if (p->ai_family == AF_INET) {
            const auto* a = reinterpret_cast<const sockaddr_in*>(p->ai_addr);
            Check(ntohs(a->sin_port) == 53 && ntohl(a->sin_addr.s_addr) == INADDR_LOOPBACK);
        } else {
            const auto* a = reinterpret_cast<const sockaddr_in6*>(p->ai_addr);
            Check(ntohs(a->sin6_port) == 53 && a->sin6_addr.s6_addr[15] == 1);
        }
        found |= 1u << ((p->ai_family == AF_INET ? 0 : 2) + (p->ai_socktype == SOCK_STREAM));
    }
    Check(found == 15);
    freeaddrinfo(list);
}

void Addresses() noexcept {
    in6_addr a{};
    Check(
        inet_pton(AF_INET6, "::ffff:192.0.2.1", &a) == 1 && a.s6_addr[11] == 255 &&
        a.s6_addr[15] == 1);
    Check(!inet_pton(AF_INET6, "1::2::3", &a) && a.s6_addr[11] == 255);
    Check(!inet_pton(AF_INET, "10.1.2.256", &a));
    addrinfo* list = nullptr;
    addrinfo  h{};
    h.ai_flags = AI_NUMERICHOST;
    Check(getaddrinfo("invalid.test", "443", &h, &list) == EAI_NONAME && !list);
    Check(getaddrinfo("::1", "65536", &h, &list) == EAI_SERVICE && !list);
    h.ai_family = AF_INET6;
    h.ai_flags |= AI_V4MAPPED;
    Check(
        !getaddrinfo("192.0.2.1", "https", &h, &list) && list && !list->ai_next &&
        list->ai_family == AF_INET6);
    char mapped[INET6_ADDRSTRLEN];
    Check(
        inet_ntop(
            AF_INET6,
            &reinterpret_cast<sockaddr_in6*>(list->ai_addr)->sin6_addr,
            mapped,
            sizeof(mapped)) &&
        MatchesText(mapped, "::ffff:192.0.2.1"));
    freeaddrinfo(list);
    h.ai_flags  = AI_PASSIVE;
    h.ai_family = AF_INET;
    Check(
        !getaddrinfo(nullptr, "https", &h, &list) && !list->ai_next &&
        list->ai_protocol == IPPROTO_TCP);
    auto* addr = reinterpret_cast<sockaddr_in*>(list->ai_addr);
    Check(addr->sin_addr.s_addr == 0 && ntohs(addr->sin_port) == 443);
    freeaddrinfo(list);
}

/**
 * @brief Force a receive restart after a prefix spanning two destination vectors.
 */
void WaitStream(int sender, int reader) noexcept {
    char bytes[9]{};
    Check(recv(reader, bytes, 8, MSG_DONTWAIT | MSG_WAITALL) == -1 && errno == EAGAIN);
    Check(send(sender, "xy", 2, 0) == 2);
    Check(recv(reader, bytes, 8, MSG_WAITALL | MSG_DONTWAIT) == 2 && MatchesText(bytes, "xy"));
    Check(send(sender, "abc", 3, 0) == 3);
    const auto child = fork();
    if (!child) {
        const timespec delay{0, 1000000};
        for (unsigned i = 0; i < 100; ++i) {
            if (recv(reader, bytes, 1, MSG_DONTWAIT | MSG_PEEK) < 0 && errno == EAGAIN) {
                Check(send(sender, "defgh", 5, 0) == 5);
                _exit(0);
            }
            Check(!nanosleep(&delay, nullptr));
        }
        _exit(1);
    }
    Check(child > 0);
    iovec vectors[10]{};
    vectors[0] = {bytes, 2};
    vectors[3] = {bytes + 2, 4};
    vectors[9] = {bytes + 6, 2};
    msghdr msg{};
    msg.msg_iov    = vectors;
    msg.msg_iovlen = 10;
    Check(recvmsg(reader, &msg, MSG_WAITALL) == 8 && MatchesText(bytes, "abcdefgh"));
    int status = -1;
    Check(waitpid(child, &status, 0) == child && !status);
    Check(send(sender, "abcd", 4, 0) == 4 && send(sender, "efgh", 4, 0) == 4);
    Check(recv(reader, bytes, 8, MSG_WAITALL | MSG_PEEK) == 8 && MatchesText(bytes, "abcdefgh"));
    Check(
        recvfrom(reader, bytes, 8, MSG_WAITALL, nullptr, nullptr) == 8 &&
        MatchesText(bytes, "abcdefgh"));
    Check(send(sender, "xyz", 3, 0) == 3 && !shutdown(sender, SHUT_WR));
    Check(recv(reader, bytes, 8, MSG_WAITALL) == 3 && bytes[2] == 'z');
    Check(!recv(reader, bytes, 8, MSG_WAITALL));
}

constinit volatile int g_interrupted = 0;

void Interrupted(int number) noexcept {
    g_interrupted = number;
}

/**
 * @brief An interrupted receive returns consumed bytes even under SA_RESTART.
 */
void PartialSignal(int sender, int reader) noexcept {
    const auto previous = signal(SIGUSR2, Interrupted);
    Check(previous != SIG_ERR && send(sender, "hi", 2, 0) == 2);
    const auto child = fork();
    char       bytes[8]{};
    if (!child) {
        const timespec delay{0, 1000000};
        for (unsigned i = 0; i < 100; ++i) {
            if (recv(reader, bytes, 1, MSG_PEEK | MSG_DONTWAIT) < 0 && errno == EAGAIN) {
                Check(!kill(getppid(), SIGUSR2));
                _exit(0);
            }
            Check(!nanosleep(&delay, nullptr));
        }
        _exit(1);
    }
    Check(child > 0);
    Check(recv(reader, bytes, sizeof(bytes), MSG_WAITALL) == 2 && MatchesText(bytes, "hi"));
    int status = -1;
    Check(g_interrupted == SIGUSR2 && waitpid(child, &status, 0) == child && !status);
    Check(signal(SIGUSR2, previous) != SIG_ERR);
}

/**
 * @brief Force TCP to reopen its receive window during a single receive call.
 */
void LargeFrame(int sender, int reader) noexcept {
    static uint8_t data[6144];
    const auto     child = fork();
    if (!child) {
        for (unsigned i = 0; i < sizeof(data); ++i) {
            data[i] = static_cast<uint8_t>(i * 7 + i / 1024);
        }
        for (unsigned sent = 0; sent < sizeof(data);) {
            const auto n = send(sender, data + sent, sizeof(data) - sent, 0);
            Check(n > 0);
            sent += n;
        }
        _exit(0);
    }
    Check(child > 0 && recv(reader, data, sizeof(data), MSG_WAITALL) == sizeof(data));
    for (unsigned i = 0; i < sizeof(data); ++i) {
        Check(data[i] == static_cast<uint8_t>(i * 7 + i / 1024));
    }
    int status = -1;
    Check(waitpid(child, &status, 0) == child && !status);
}

/**
 * @brief A descriptor attachment ends a stream read even if more bytes are ready.
 */
void ControlBoundary(int sender, int reader) noexcept {
    int ends[2];
    Check(!pipe(ends));
    char                           data[4] = "A";
    iovec                          vector{data, 1};
    alignas(cmsghdr) unsigned char control[CMSG_SPACE(sizeof(int))]{};
    msghdr                         msg{};
    msg.msg_iov        = &vector;
    msg.msg_iovlen     = 1;
    msg.msg_control    = control;
    msg.msg_controllen = sizeof(control);
    auto* item         = CMSG_FIRSTHDR(&msg);
    item->cmsg_len     = CMSG_LEN(sizeof(int));
    item->cmsg_level   = SOL_SOCKET;
    item->cmsg_type    = SCM_RIGHTS;
    __builtin_memcpy(CMSG_DATA(item), ends, sizeof(int));
    Check(sendmsg(sender, &msg, 0) == 1 && !close(ends[0]));
    Check(send(sender, "BCD", 3, 0) == 3);
    vector.iov_len = 4;
    data[0]        = 0;
    Check(recvmsg(reader, &msg, MSG_WAITALL | MSG_CMSG_CLOEXEC) == 1 && data[0] == 'A');
    item = CMSG_FIRSTHDR(&msg);
    Check(item && item->cmsg_type == SCM_RIGHTS && item->cmsg_len == CMSG_LEN(sizeof(int)));
    int received;
    __builtin_memcpy(&received, CMSG_DATA(item), sizeof(int));
    Check(fcntl(received, F_GETFD) == FD_CLOEXEC);
    Check(write(ends[1], "x", 1) == 1 && read(received, data, 1) == 1 && data[0] == 'x');
    Check(!close(received) && !close(ends[1]));
    Check(recv(reader, data, 3, MSG_WAITALL) == 3 && MatchesText(data, "BCD"));
}

void LocalWait() noexcept {
    int pair[2];
    Check(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    ControlBoundary(pair[0], pair[1]);
    PartialSignal(pair[0], pair[1]);
    WaitStream(pair[0], pair[1]);
    Check(!close(pair[0]) && !close(pair[1]));
    Check(!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair));
    char data[4]{};
    Check(send(pair[0], "a", 1, 0) == 1 && send(pair[0], "b", 1, 0) == 1);
    Check(recv(pair[1], data, 4, MSG_WAITALL) == 1 && data[0] == 'a');
    Check(recv(pair[1], data, 4, MSG_WAITALL) == 1 && data[0] == 'b');
    Check(!close(pair[0]) && !close(pair[1]));
}

constexpr unsigned kTimeoutUs = 3000;

/**
 * @brief Configures a subsecond timeout.
 * @param fd Socket under test.
 * @param option Receive or send timeout selector.
 * @param micros Microseconds below one second, zero disables the timeout.
 */
void SetLimit(int fd, int option, unsigned micros) noexcept {
    const timeval limit{0, micros};
    Check(!setsockopt(fd, SOL_SOCKET, option, &limit, sizeof(limit)));
}

/**
 * @brief Checks the complete interval returned by the socket.
 * @param fd Socket or duplicate descriptor.
 * @param option Timeout selector.
 * @param micros Expected subsecond interval in microseconds.
 */
void VerifyLimit(int fd, int option, unsigned micros) noexcept {
    timeval   limit{-1, -1};
    socklen_t size = sizeof(limit);
    Check(!getsockopt(fd, SOL_SOCKET, option, &limit, &size));
    Check(size == sizeof(limit) && limit.tv_sec == 0 && limit.tv_usec == micros);
}

/**
 * @brief Measures an operation expected to exhaust its timeout.
 * @param run Blocking call on a socket with an active deadline.
 * @return Elapsed monotonic time in nanoseconds.
 */
uint64_t Timeout(auto run) noexcept {
    const auto start   = Now();
    const auto result  = run();
    const int  error   = errno;
    const auto elapsed = Now() - start;
    Check(result == -1 && error == EAGAIN && elapsed >= kTimeoutUs * 1000);
    return elapsed;
}

/**
 * @brief Checks partial reads and expiry on a connected stream.
 * @param sender Writable peer.
 * @param reader Peer receiving the test payload.
 */
void TimedStream(int sender, int reader) noexcept {
    char data[8]{};
    SetLimit(reader, SO_RCVTIMEO, kTimeoutUs);
    Check(send(sender, "abc", 3, 0) == 3);
    const auto start = Now();
    Check(recv(reader, data, sizeof(data), MSG_WAITALL) == 3 && MatchesText(data, "abc"));
    Check(Now() - start >= kTimeoutUs * 1000);
    Check(send(sender, "z", 1, 0) == 1 && recv(reader, data, 1, 0) == 1 && data[0] == 'z');
    SetLimit(reader, SO_RCVTIMEO, 0);
}

/**
 * @brief Exercises timeout inheritance, aliasing, rollback and blocked I/O.
 */
void SocketLimits() noexcept {
    int pair[2];
    Check(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));

    const int reader = pair[1], sender = pair[0];
    const int alias = dup(reader);
    Check(alias >= 0);

    VerifyLimit(reader, SO_RCVTIMEO, 0);
    VerifyLimit(reader, SO_SNDTIMEO, 0);
    SetLimit(alias, SO_RCVTIMEO, kTimeoutUs);
    VerifyLimit(reader, SO_RCVTIMEO, kTimeoutUs);
    VerifyLimit(reader, SO_SNDTIMEO, 0);
    VerifyLimit(sender, SO_RCVTIMEO, 0);

    timeval invalid{0, 1000000};
    Check(
        setsockopt(reader, SOL_SOCKET, SO_RCVTIMEO, &invalid, sizeof(invalid)) == -1 &&
        errno == EDOM);
    Check(setsockopt(reader, SOL_SOCKET, SO_RCVTIMEO, &invalid, 1) == -1 && errno == EINVAL);
    Check(
        setsockopt(reader, SOL_SOCKET, SO_RCVTIMEO, nullptr, sizeof(invalid)) == -1 &&
        errno == EFAULT);
    invalid = {INT64_MAX, 0};
    Check(
        setsockopt(reader, SOL_SOCKET, SO_RCVTIMEO, &invalid, sizeof(invalid)) == -1 &&
        errno == EOVERFLOW);
    VerifyLimit(reader, SO_RCVTIMEO, kTimeoutUs);

    socklen_t size = sizeof(invalid.tv_sec);
    Check(
        !getsockopt(reader, SOL_SOCKET, SO_RCVTIMEO, &invalid, &size) &&
        size == sizeof(invalid.tv_sec) && !invalid.tv_sec);
    Check(!close(alias));

    char  byte = 0;
    iovec vec{&byte, 1};
    Timeout([&] { return readv(reader, &vec, 1); });
    for (int i = 0; i < 5; ++i) {
        auto elapsed = Timeout([&] { return recv(reader, &byte, 1, 0); });
        Check(elapsed < UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
    }

    TimedStream(sender, reader);

    SetLimit(sender, SO_SNDTIMEO, kTimeoutUs);
    static char chunk[4096];
    size_t      total = 0;
    while (true) {
        const auto n = send(sender, chunk, sizeof(chunk), MSG_DONTWAIT);
        if (n < 0) {
            Check(errno == EAGAIN && total != 0);
            break;
        }
        Check(n > 0 && total < 1024 * 1024);
        total += n;
    }

    Timeout([&] { return send(sender, &byte, 1, 0); });
    Timeout([&] { return writev(sender, &vec, 1); });
    Check(read(reader, &byte, 1) == 1 && write(sender, &byte, 1) == 1);
    Check(!close(sender) && !close(reader));
}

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

void Transfer(int family, bool stream) noexcept {
    addrinfo h{};
    h.ai_family    = family;
    h.ai_socktype  = stream ? SOCK_STREAM : SOCK_DGRAM;
    addrinfo* list = nullptr;
    Check(!getaddrinfo(
        family == AF_INET ? "127.0.0.1" : "::1", stream ? "23043" : "23042", &h, &list));
    const int server = socket(family, h.ai_socktype, 0);
    const int client = socket(family, h.ai_socktype, 0);
    Check(server >= 0 && client >= 0 && !bind(server, list->ai_addr, list->ai_addrlen));
    Check(
        Option(server, SO_DOMAIN, family) &&
        Option(client, SO_PROTOCOL, stream ? IPPROTO_TCP : IPPROTO_UDP));
    Check(Option(server, SO_ACCEPTCONN, 0));
    int peer = server;
    if (stream) {
        SetLimit(server, SO_RCVTIMEO, kTimeoutUs);
        SetLimit(server, SO_SNDTIMEO, kTimeoutUs);
        Check(!listen(server, 2));
        Timeout([&] { return accept(server, nullptr, nullptr); });
        Check(!connect(client, list->ai_addr, list->ai_addrlen));
        Check(Option(server, SO_ACCEPTCONN, 1));
        Check(accept4(server, nullptr, nullptr, -1) == -1 && errno == EINVAL);
        peer = accept4(server, nullptr, nullptr, SOCK_CLOEXEC | SOCK_CLOFORK | SOCK_NONBLOCK);
        Check(peer >= 0 && Option(peer, SO_ACCEPTCONN, 0) && Option(peer, SO_DOMAIN, family));
        Check(
            fcntl(peer, F_GETFD) == (FD_CLOEXEC | FD_CLOFORK) &&
            (fcntl(peer, F_GETFL) & O_NONBLOCK));
        const auto child = fork();
        if (!child) {
            _exit(fcntl(peer, F_GETFD) == -1 && errno == EBADF ? 0 : 1);
        }
        int status = -1;
        Check(child > 0 && waitpid(child, &status, 0) == child && !status);

        /*
         * WaitStream uses an inherited reader to observe its parent's receive progress.
         */
        Check(!fcntl(peer, F_SETFD, FD_CLOEXEC) && !fcntl(peer, F_SETFL, 0));
        VerifyLimit(peer, SO_RCVTIMEO, kTimeoutUs);
        VerifyLimit(peer, SO_SNDTIMEO, kTimeoutUs);
        SetLimit(peer, SO_SNDTIMEO, 0);
        TimedStream(client, peer);
    } else {
        char byte;
        SetLimit(peer, SO_RCVTIMEO, kTimeoutUs);
        Timeout([&] { return recvfrom(peer, &byte, 1, 0, nullptr, nullptr); });
        SetLimit(peer, SO_RCVTIMEO, 0);
    }
    char  hello[] = "ABCDEF";
    iovec input[10]{};
    input[0] = {hello, 2};
    input[9] = {hello + 2, 4};
    msghdr tx{};
    tx.msg_iov    = input;
    tx.msg_iovlen = 10;
    if (!stream) {
        tx.msg_name    = list->ai_addr;
        tx.msg_namelen = list->ai_addrlen;
    }
    char  data[7]{};
    iovec output[] = {
        {    data, 2},
        {data + 2, 4}
    };
    sockaddr_in6 source{};
    msghdr       rx{};
    rx.msg_iov     = output;
    rx.msg_iovlen  = 2;
    rx.msg_name    = &source;
    rx.msg_namelen = sizeof(source);
    Check(recvmsg(peer, &rx, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    Check(sendmsg(client, &tx, MSG_NOSIGNAL) == 6);
    output[1].iov_base = nullptr;
    Check(recvmsg(peer, &rx, 0) == -1 && errno == EFAULT && !data[0]);
    output[1] = {data + 2, 1};
    Check(
        recvmsg(peer, &rx, MSG_PEEK | (stream ? 0 : MSG_TRUNC | MSG_WAITALL)) == (stream ? 3 : 6));
    Check(MatchesText(data, "ABC") && rx.msg_flags == (stream ? 0 : MSG_TRUNC));
    if (!stream) {
        Check(
            source.sin6_family == family && source.sin6_port && rx.msg_namelen == list->ai_addrlen);
    }
    output[1].iov_len = 4;
    Check(
        recvmsg(peer, &rx, 0) == 6 && !rx.msg_flags && !rx.msg_controllen &&
        MatchesText(data, hello));
    if (stream) {
        Batch([&] {
            Check(
                sendmsg(client, &tx, 0) == 6 && recvmsg(peer, &rx, 0) == 6 &&
                MatchesText(data, hello));
        });
        sockaddr_in remote{};
        socklen_t   size = sizeof(remote);
        Check(send(client, hello, 6, 0) == 6);
        Check(
            recvfrom(peer, data, 6, MSG_WAITALL, reinterpret_cast<sockaddr*>(&remote), &size) ==
                6 &&
            size == sizeof(remote) && remote.sin_family == AF_INET && remote.sin_port &&
            ntohl(remote.sin_addr.s_addr) == INADDR_LOOPBACK && MatchesText(data, hello));
        LargeFrame(client, peer);
        WaitStream(client, peer);
        rx.msg_flags      = MSG_TRUNC;
        rx.msg_controllen = 12;
        rx.msg_namelen    = sizeof(source);
        Check(recvmsg(peer, &rx, 0) == 0 && !rx.msg_flags && !rx.msg_controllen && !rx.msg_namelen);
        Check(!close(peer));
    }
    Check(!close(server) && !close(client));
    freeaddrinfo(list);
}

void Notifications() noexcept {
    sigset_t blocked{}, saved{};
    Check(!sigaddset(&blocked, SIGUSR1) && !sigprocmask(SIG_BLOCK, &blocked, &saved));
    const mq_attr attr{0, 2, 4, 0};
    const auto    q      = mq_open("/arrival", O_RDWR | O_CREAT | O_EXCL, 0600, &attr);
    const auto    second = mq_open("/arrival", O_RDWR);
    Check(q >= 0 && second >= 0 && !mq_unlink("/arrival"));
    sigevent event{};
    event.sigev_notify          = SIGEV_SIGNAL;
    event.sigev_signo           = SIGUSR1;
    event.sigev_value.sival_int = 41;
    Check(!mq_notify(second, &event));
    Check(mq_notify(q, &event) == -1 && errno == EBUSY);
    Check(!mq_close(second) && !mq_notify(q, &event));
    const auto child = fork();
    if (!child) {
        Check(!mq_notify(q, nullptr) && !mq_send(q, "x", 1, 1));
        _exit(0);
    }
    int status = -1;
    Check(child > 0 && waitpid(child, &status, 0) == child && !status);
    siginfo_t info{};
    timespec  zero{};
    Check(
        sigtimedwait(&blocked, &info, &zero) == SIGUSR1 && info.si_code == SI_MESGQ &&
        info.si_value.sival_int == 41 && info.si_pid == child);
    char data[4]{};
    Check(mq_receive(q, data, 4, nullptr) == 1 && !mq_send(q, "x", 1, 1));
    Check(sigtimedwait(&blocked, &info, &zero) == -1 && errno == EAGAIN);
    Check(!mq_notify(q, &event) && !mq_send(q, "y", 1, 1));
    Check(sigtimedwait(&blocked, &info, &zero) == -1 && errno == EAGAIN);
    Check(mq_receive(q, data, 4, nullptr) == 1 && mq_receive(q, data, 4, nullptr) == 1);
    Check(!mq_send(q, "z", 1, 1) && sigtimedwait(&blocked, &info, &zero) == SIGUSR1);
    Check(mq_receive(q, data, 4, nullptr) == 1);
    event.sigev_notify = SIGEV_NONE;
    Check(!mq_notify(q, &event) && !mq_send(q, "z", 1, 1) && !mq_notify(q, &event));
    Check(!mq_notify(q, nullptr) && !mq_close(q) && !sigprocmask(SIG_SETMASK, &saved, nullptr));
}
}  // namespace

int UserMain(int, char**, char**) noexcept {
    Addresses();
    FormatAddresses();
    Batch(Databases);
    Batch(Resolve);
    DnsLookup();
    Transfer(AF_INET, false);
    Transfer(AF_INET6, false);
    Transfer(AF_INET, true);
    SocketLimits();
    LocalWait();
    Notifications();
    Check(Print(1, "network OK\n"));
    return 0;
}
