/**
 * @file thread-inet.cc
 * @brief Native byte order, address syntax and concurrent network database iteration.
 */

#include "user/include/arpa/inet.h"
#include "user/include/errno.h"
#include "user/include/netdb.h"
#include "user/include/pthread.h"
#include "user/include/string.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Verifies wire bytes independently of the inverse conversion.
 */
void Wire() noexcept {
    /*
     * A pair of incorrect swaps would still pass a round trip on big-endian targets.
     */
    const uint16_t port = htons(0x1234);
    const uint32_t ip   = htonl(0xc000022a);
    if (memcmp(&port, "\x12\x34", 2) || memcmp(&ip, "\xc0\x00\x02\x2a", 4) ||
        ntohs(port) != 0x1234 || ntohl(ip) != 0xc000022a || strcmp(inet_ntoa({ip}), "192.0.2.42")) {
        _exit(71);
    }

    /*
     * Legacy syntax admits fewer components and explicit bases. Strict parsing must not.
     */
    const char* forms[] = {"192.0.2.42", "0300.0.0x22a", "192.554", "0xc000022a", "3221226026"};
    for (const char* text : forms) {
        uint32_t   output  = 0;
        const bool decimal = text == forms[0];
        if (inet_addr(text) != ip || inet_pton(AF_INET, text, &output) != decimal ||
            output != (decimal ? ip : 0)) {
            _exit(72);
        }
    }

    /*
     * Check overflow before and after assigning the width of the final component.
     */
    const char* invalid[] = {
        "",
        "1.",
        "1..2",
        "08",
        "0x",
        "0x:",
        "1.2.3.4.5",
        "256.1",
        "1.16777216",
        "1.2.65536",
        "1.2.3.256",
        "4294967296",
        "0x100000000",
        "040000000000",
        " 1",
        "-1"};
    for (const char* text : invalid) {
        if (inet_addr(text) != INADDR_NONE) {
            _exit(73);
        }
    }
}

/**
 * @brief Checks exact-fit formatting, short buffers, compression and unsupported families.
 */
void Literals() noexcept {
    /*
     * Both zero runs have equal length, so compression must prefer the first.
     */
    in6_addr       address{};
    char           text[INET6_ADDRSTRLEN] = "unchanged";
    constexpr char expected[]             = "1::2:0:0:3:4";
    if (inet_pton(AF_INET6, "1:0:0:2:0:0:3:4", &address) != 1 ||
        inet_ntop(AF_INET6, &address, text, sizeof(expected) - 1) || errno != ENOSPC ||
        strcmp(text, "unchanged") ||
        inet_ntop(AF_INET6, &address, text, sizeof(expected)) != text || strcmp(text, expected)) {
        _exit(74);
    }

    /*
     * A malformed suffix must not publish a partially parsed address.
     */
    const auto  original  = address;
    const char* invalid[] = {
        "1::2::3", ":::1", "fe80::1%2", "::ffff:1.2.3.256", "1:2:3:4:5:6:7:8::"};
    for (const char* literal : invalid) {
        if (inet_pton(AF_INET6, literal, &address) ||
            memcmp(&original, &address, sizeof(address))) {
            _exit(75);
        }
    }
    if (inet_pton(-1, "::", &address) != -1 || errno != EAFNOSUPPORT ||
        inet_ntop(-1, &address, text, sizeof(text)) || errno != EAFNOSUPPORT ||
        inet_pton(AF_INET6, "::FFFF:192.0.2.42", &address) != 1 ||
        !inet_ntop(AF_INET6, &address, text, sizeof(text)) || strcmp(text, "::ffff:192.0.2.42")) {
        _exit(76);
    }
}

/**
 * @brief Verifies single evaluation, prefix boundaries and multicast scope masks.
 */
void Categories() noexcept {
    /*
     * Exercise both linkable constants and compile-time initializers.
     */
    constexpr in6_addr addresses[] = {IN6ADDR_ANY_INIT, IN6ADDR_LOOPBACK_INIT};
    unsigned           index       = 0;
    if (!IN6_IS_ADDR_UNSPECIFIED(&addresses[index++]) || index != 1 ||
        !IN6_IS_ADDR_LOOPBACK(&addresses[index++]) || index != 2 ||
        memcmp(&addresses[0], &in6addr_any, 16) || memcmp(&addresses[1], &in6addr_loopback, 16) ||
        IN6_IS_ADDR_V4COMPAT(&in6addr_any) || IN6_IS_ADDR_V4COMPAT(&in6addr_loopback)) {
        _exit(87);
    }

    /*
     * The two unicast ranges differ only in the high bits of the second byte.
     */
    in6_addr ip{};
    if (inet_pton(AF_INET6, "febf::1", &ip) != 1 || !IN6_IS_ADDR_LINKLOCAL(&ip) ||
        IN6_IS_ADDR_SITELOCAL(&ip) || IN6_IS_ADDR_MC_NODELOCAL(&ip) ||
        inet_pton(AF_INET6, "fec0::1", &ip) != 1 || !IN6_IS_ADDR_SITELOCAL(&ip) ||
        IN6_IS_ADDR_LINKLOCAL(&ip) || inet_pton(AF_INET6, "::2", &ip) != 1 ||
        !IN6_IS_ADDR_V4COMPAT(&ip) || IN6_IS_ADDR_V4MAPPED(&ip) ||
        inet_pton(AF_INET6, "::ffff:1.2.3.4", &ip) != 1 || !IN6_IS_ADDR_V4MAPPED(&ip) ||
        IN6_IS_ADDR_V4COMPAT(&ip)) {
        _exit(88);
    }

    /*
     * Every combination of flags and scope must match only its own multicast class.
     */
    ipv6_mreq request{};
    auto*     group   = &request.ipv6mr_multiaddr;
    group->s6_addr[0] = 0xff;
    for (unsigned tag = 0; tag < 256; ++tag) {
        const unsigned scope = tag & 15;
        group->s6_addr[1]    = static_cast<unsigned char>(tag);
        if (!IN6_IS_ADDR_MULTICAST(group) || IN6_IS_ADDR_MC_NODELOCAL(group) != (scope == 1) ||
            IN6_IS_ADDR_MC_LINKLOCAL(group) != (scope == 2) ||
            IN6_IS_ADDR_MC_SITELOCAL(group) != (scope == 5) ||
            IN6_IS_ADDR_MC_ORGLOCAL(group) != (scope == 8) ||
            IN6_IS_ADDR_MC_GLOBAL(group) != (scope == 14)) {
            _exit(89);
        }
    }
}

/**
 * @brief Verifies database exhaustion, rewind and network-order lookup.
 */
void Records() noexcept {
    /*
     * Both transports use the same port. A transport mismatch must not select another row.
     */
    const auto* dns = getservbyname("domain", "udp");
    if (!dns || dns->s_port != htons(53) || getservbyport(htons(53), "udp") != dns ||
        getservbyport(htons(53), nullptr) == dns || getservbyname("http", "udp") ||
        getservbyname("absent", nullptr) || getprotobyname("absent") || getprotobynumber(-1) ||
        !getprotobyname("icmpv6") || getprotobyname("icmpv6") != getprotobynumber(IPPROTO_ICMPV6)) {
        _exit(77);
    }

    /*
     * The two cursors must advance independently of each other and of direct lookup.
     */
    setservent(1);
    setprotoent(0);
    for (unsigned i = 0; i < 6; ++i) {
        const auto* service  = getservent();
        const auto* protocol = getprotoent();
        if (!service || !protocol || getservbyname(service->s_name, service->s_proto) != service ||
            getprotobynumber(protocol->p_proto) != protocol) {
            _exit(78);
        }
    }
    if (getservent() || getprotoent() || getservent() || getprotoent()) {
        _exit(79);
    }
    endservent();
    endprotoent();
    if (!getservent() || !getprotoent()) {
        _exit(80);
    }
}

/**
 * @brief Verifies heap-backed address lists, reverse lookup and atomic result publication.
 */
void Resolve() noexcept {
    /*
     * The first entry alone owns the canonical name. Both loopback families must resolve.
     */
    addrinfo hints{};
    hints.ai_flags    = AI_CANONNAME;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* list    = nullptr;
    if (getaddrinfo("localhost", "https", &hints, &list) || !list || !list->ai_canonname ||
        strcmp(list->ai_canonname, "localhost") || !list->ai_next || list->ai_next->ai_canonname ||
        list->ai_next->ai_next || list->ai_family == list->ai_next->ai_family) {
        _exit(90);
    }
    for (auto* entry = list; entry; entry = entry->ai_next) {
        /*
         * Verify that insufficient space for the service leaves both outputs intact.
         */
        char host[64]    = "host";
        char service[16] = "service";
        if (entry->ai_protocol != IPPROTO_TCP ||
            getnameinfo(
                entry->ai_addr, entry->ai_addrlen, host, sizeof(host), service, 2, NI_NAMEREQD) !=
                EAI_OVERFLOW ||
            strcmp(host, "host") || strcmp(service, "service") ||
            getnameinfo(
                entry->ai_addr,
                entry->ai_addrlen,
                host,
                sizeof(host),
                service,
                sizeof(service),
                NI_NAMEREQD) ||
            strcmp(host, "localhost") || strcmp(service, "https")) {
            _exit(91);
        }
    }
    freeaddrinfo(list);

    /*
     * Check mapped IPv4 and an IPv6 numeric scope at the unsigned limit.
     */
    hints.ai_family = AF_INET6;
    hints.ai_flags  = AI_V4MAPPED | AI_NUMERICHOST;
    if (getaddrinfo("192.0.2.42", "80", &hints, &list) || !list || list->ai_family != AF_INET6 ||
        list->ai_addrlen != sizeof(sockaddr_in6) ||
        !IN6_IS_ADDR_V4MAPPED(&reinterpret_cast<sockaddr_in6*>(list->ai_addr)->sin6_addr)) {
        _exit(92);
    }
    freeaddrinfo(list);
    char numeric[64]{};
    if (getaddrinfo("fe80::1%4294967295", nullptr, &hints, &list) || !list ||
        getnameinfo(
            list->ai_addr,
            list->ai_addrlen,
            numeric,
            sizeof(numeric),
            nullptr,
            0,
            NI_NUMERICHOST) ||
        strcmp(numeric, "fe80::1%4294967295")) {
        _exit(93);
    }
    freeaddrinfo(list);
    if (getaddrinfo("fe80::1%4294967296", nullptr, &hints, &list) != EAI_NONAME || list ||
        getaddrinfo("localhost", "http", &hints, &list) != EAI_NONAME || list ||
        getaddrinfo("::1", "65536", &hints, &list) != EAI_SERVICE || list ||
        !gai_strerror(EAI_SERVICE)[0]) {
        _exit(94);
    }
}

/**
 * @brief Exercises reentrant text conversion with a caller-owned output slot.
 * @param slot Location for a single protocol record claimed by this worker.
 * @return Null after successful conversion.
 */
void* Worker(void* slot) noexcept {
    *static_cast<protoent**>(slot) = getprotoent();
    for (unsigned i = 0; i < 32; ++i) {
        /*
         * Keep text and binary representations private to each worker.
         */
        in6_addr ip{};
        char     text[INET6_ADDRSTRLEN];
        if (inet_pton(AF_INET6, "2001:db8::1234", &ip) != 1 ||
            inet_ntop(AF_INET6, &ip, text, sizeof(text)) != text ||
            strcmp(text, "2001:db8::1234")) {
            _exit(81);
        }
    }
    return nullptr;
}
}  // namespace

/**
 * @brief Reports success after all six records have been consumed exactly once.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Wire();
    Literals();
    Categories();
    Records();
    Resolve();

    /*
     * Each worker owns one result until joined. Fetching after exhaustion must remain safe.
     */
    pthread_t workers[10]{};
    protoent* rows[10]{};
    setprotoent(1);
    /*
     * Small address windows can fill before ten joinable stacks fit. Require at least
     * three pending workers, collect one at capacity and retry the same assignment.
     */
    unsigned joined = 0;
    for (unsigned i = 0; i < 10; ++i) {
        workers[i]      = ~0UL;
        const int error = pthread_create(&workers[i], nullptr, Worker, &rows[i]);
        if (error == EAGAIN && i - joined >= 3 && workers[i] == ~0UL) {
            if (pthread_join(workers[joined++], nullptr) ||
                pthread_create(&workers[i], nullptr, Worker, &rows[i])) {
                _exit(86);
            }
        } else if (error) {
            _exit(82);
        }
    }

    /*
     * Count non-null results and reject duplicate claims after the remaining joins.
     */
    unsigned count = 0;
    for (unsigned i = 0; i < 10; ++i) {
        if (i >= joined && pthread_join(workers[i], nullptr)) {
            _exit(83);
        }
        if (rows[i]) {
            ++count;
            for (unsigned j = 0; j < i; ++j) {
                if (rows[j] == rows[i]) {
                    _exit(84);
                }
            }
        }
    }
    endprotoent();
    _exit(count == 6 ? 47 : 85);
}
