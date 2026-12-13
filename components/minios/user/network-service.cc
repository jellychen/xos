/**
 * @file network-service.cc
 * @brief Allocation-free protocol and service database lookups.
 */

#include "user/network-service.h"

#include "kernel/text.h"
#include "user/include/netdb.h"
#include "user/include/netinet/in.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using XOS::MiniOS::User::kServices;

constinit char     g_tcp[]         = "tcp";
constinit char     g_udp[]         = "udp";
constinit char     g_ip[]          = "ip";
constinit char     g_icmp[]        = "icmp";
constinit char     g_ipv6[]        = "ipv6";
constinit char     g_icmp6[]       = "ipv6-icmp";
constinit char     g_shortIcmp6[]  = "icmpv6";
constinit char*    g_icmpAliases[] = {g_shortIcmp6, nullptr};
constinit char*    g_noAliases[]   = {nullptr};
constinit protoent g_protocols[]   = {
    {   g_ip,   g_noAliases,     IPPROTO_IP},
    { g_icmp,   g_noAliases,   IPPROTO_ICMP},
    {  g_tcp,   g_noAliases,    IPPROTO_TCP},
    {  g_udp,   g_noAliases,    IPPROTO_UDP},
    { g_ipv6,   g_noAliases,   IPPROTO_IPV6},
    {g_icmp6, g_icmpAliases, IPPROTO_ICMPV6}
};

/**
 * @brief Expand shared services into one stable record per supported transport.
 */
struct ServiceRecords {
    /**
     * @brief Protocol-specific records with network-order ports for service lookup.
     */
    servent entries_[2 * sizeof(kServices) / sizeof(kServices[0])]{};

    /**
     * @brief Number of initialized service records.
     */
    unsigned count_{};

    consteval ServiceRecords() {
        for (const auto& item : kServices) {
            const auto port = __builtin_bswap16(static_cast<uint16_t>(item.port_));

            /*
             * The POSIX record predates const-qualified names. Storage is borrowed.
             */
            auto* name = const_cast<char*>(item.name_);
            if (item.type_ != SOCK_DGRAM) {
                entries_[count_++] = {name, g_noAliases, port, g_tcp};
            }
            if (item.type_ != SOCK_STREAM) {
                entries_[count_++] = {name, g_noAliases, port, g_udp};
            }
        }
    }
};

constinit ServiceRecords g_records{};

servent* FindService(const char* protocol, auto matches) noexcept {
    for (unsigned i = 0; i < g_records.count_; ++i) {
        auto& entry = g_records.entries_[i];
        if (matches(entry) && (!protocol || MatchesText(protocol, entry.s_proto))) {
            return &entry;
        }
    }
    return nullptr;
}
}  // namespace

extern "C" servent* getservbyname(const char* name, const char* protocol) noexcept {
    return FindService(
        protocol, [name](const servent& entry) { return name && MatchesText(name, entry.s_name); });
}

extern "C" servent* getservbyport(int port, const char* protocol) noexcept {
    return FindService(protocol, [port](const servent& entry) { return port == entry.s_port; });
}

extern "C" protoent* getprotobyname(const char* name) noexcept {
    if (!name) {
        return nullptr;
    }
    for (auto& entry : g_protocols) {
        if (MatchesText(name, entry.p_name)) {
            return &entry;
        }
        for (auto** alias = entry.p_aliases; *alias; ++alias) {
            if (MatchesText(name, *alias)) {
                return &entry;
            }
        }
    }
    return nullptr;
}

extern "C" protoent* getprotobynumber(int number) noexcept {
    for (auto& entry : g_protocols) {
        if (number == entry.p_proto) {
            return &entry;
        }
    }
    return nullptr;
}
