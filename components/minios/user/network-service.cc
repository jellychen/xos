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

/*
 * Names and aliases remain valid for the lifetime of the process.
 */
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

    /**
     * @brief Builds network-order records without runtime initialization.
     */
    consteval ServiceRecords() {
        for (const auto& item : kServices) {
            /*
             * Record ports must have the same byte layout on both MIPS variants.
             */
            const auto host = static_cast<uint16_t>(item.port_);
            const auto port =
                __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? host : __builtin_bswap16(host);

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

/*
 * Process-local cursors are independent of direct lookups. No file descriptors are used.
 */
constinit ServiceRecords g_records{};
constinit unsigned       g_serviceIndex  = 0;
constinit unsigned       g_protocolIndex = 0;

/**
 * @brief Claims one record without advancing beyond the end of the database.
 * @param cursor Shared index for this database.
 * @param limit Number of initialized entries.
 * @return Unique index since the last reset, or limit at end.
 */
unsigned Advance(unsigned& cursor, unsigned limit) noexcept {
    /*
     * The records are constant-initialized, so only the index requires atomic access.
     */
    unsigned index = __atomic_load_n(&cursor, __ATOMIC_RELAXED);
    while (index < limit) {
        if (__atomic_compare_exchange_n(
                &cursor, &index, index + 1, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            break;
        }
    }
    return index;
}

/**
 * @brief Searches the built-in service table in declaration order.
 * @param protocol Optional transport filter.
 * @param matches Name or port predicate.
 * @return Borrowed record or null.
 */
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

/**
 * @brief Looks up a service by name.
 * @param name Canonical service name.
 * @param protocol Transport filter or null.
 * @return Borrowed record or null if absent.
 */
extern "C" servent* getservbyname(const char* name, const char* protocol) noexcept {
    return FindService(
        protocol, [name](const servent& entry) { return name && MatchesText(name, entry.s_name); });
}

/**
 * @brief Looks up a service by port.
 * @param port Network-order port.
 * @param protocol Transport filter or null.
 * @return Borrowed record or null if absent.
 */
extern "C" servent* getservbyport(int port, const char* protocol) noexcept {
    return FindService(protocol, [port](const servent& entry) { return port == entry.s_port; });
}

/**
 * @brief Looks up a protocol by name.
 * @param name Canonical name or alias.
 * @return Borrowed record or null if absent.
 */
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

/**
 * @brief Looks up a protocol by number.
 * @param number Host-order protocol number.
 * @return Borrowed record or null if absent.
 */
extern "C" protoent* getprotobynumber(int number) noexcept {
    for (auto& entry : g_protocols) {
        if (number == entry.p_proto) {
            return &entry;
        }
    }
    return nullptr;
}

/**
 * @brief Rewinds the protocol enumeration.
 * @param stayopen Connection hint for a permanently resident database.
 */
extern "C" void setprotoent(int stayopen) noexcept {
    static_cast<void>(stayopen);
    __atomic_store_n(&g_protocolIndex, 0u, __ATOMIC_RELAXED);
}

/**
 * @brief Reads the next protocol entry from the process cursor.
 * @return Borrowed record or null at end of enumeration.
 */
extern "C" struct protoent* getprotoent(void) noexcept {
    /*
     * Never form a pointer to an unused record at end of enumeration.
     */
    const unsigned limit = sizeof(g_protocols) / sizeof(g_protocols[0]);
    const unsigned index = Advance(g_protocolIndex, limit);
    return index < limit ? &g_protocols[index] : nullptr;
}

/**
 * @brief Closes and resets the protocol enumeration.
 */
extern "C" void endprotoent(void) noexcept {
    __atomic_store_n(&g_protocolIndex, 0u, __ATOMIC_RELAXED);
}

/**
 * @brief Rewinds the service enumeration.
 * @param stayopen Connection hint for a permanently resident database.
 */
extern "C" void setservent(int stayopen) noexcept {
    static_cast<void>(stayopen);
    __atomic_store_n(&g_serviceIndex, 0u, __ATOMIC_RELAXED);
}

/**
 * @brief Reads the next service entry from the process cursor.
 * @return Borrowed record or null at end of enumeration.
 */
extern "C" struct servent* getservent(void) noexcept {
    /*
     * Never form a pointer to an unused record at end of enumeration.
     */
    const unsigned limit = g_records.count_;
    const unsigned index = Advance(g_serviceIndex, limit);
    return index < limit ? &g_records.entries_[index] : nullptr;
}

/**
 * @brief Closes and resets the service enumeration.
 */
extern "C" void endservent(void) noexcept {
    __atomic_store_n(&g_serviceIndex, 0u, __ATOMIC_RELAXED);
}
