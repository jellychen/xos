/**
 * @file netdb.cc
 * @brief Native socket address parsing and service selection.
 */

#include "user/include/netdb.h"
#include "kernel/text.h"
#include "user/dns-client.h"
#include "user/network-service.h"
#include "user/include/arpa/inet.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using namespace XOS::MiniOS::User;

bool ParseFour(const char* p, uint8_t* bytes) noexcept {
    for (int i = 0; i < 4; ++i) {
        const char* start = p;
        unsigned    value = 0;
        while (*p >= '0' && *p <= '9') {
            value = value * 10 + (*p++ - '0');
            if (value > 255 || (p - start > 1 && *start == '0')) {
                return false;
            }
        }
        if (start == p || *p != (i == 3 ? 0 : '.')) {
            return false;
        }
        bytes[i] = value;
        ++p;
    }
    return true;
}

/**
 * @brief Track one compression gap and expand it only after validating the suffix.
 */
bool ParseSix(const char* p, uint8_t* bytes) noexcept {
    int used = 0;
    int gap  = -1;
    if (*p == ':') {
        if (*++p != ':') {
            return false;
        }
        ++p;
        gap = 0;
    }
    while (*p) {
        if (used == 16) {
            return false;
        }

        const char* start = p;
        unsigned    value = 0;
        while (*p && *p != ':' && *p != '.') {
            const unsigned char c     = *p++;
            const int           lower = c | 32;
            if (p - start > 4) {
                return false;
            }
            if (c >= '0' && c <= '9') {
                value = value * 16 + c - '0';
            } else if (lower >= 'a' && lower <= 'f') {
                value = value * 16 + lower - 'a' + 10;
            } else {
                return false;
            }
        }
        if (p == start) {
            return false;
        }
        if (*p == '.') {
            if (used > 12 || !ParseFour(start, bytes + used)) {
                return false;
            }
            used += 4;
            break;
        }
        bytes[used++] = value >> 8;
        bytes[used++] = value;
        if (!*p) {
            break;
        }
        if (!*++p) {
            return false;
        }
        if (*p == ':') {
            if (gap >= 0) {
                return false;
            }
            gap = used;
            ++p;
        }
    }
    if (gap < 0) {
        return used == 16;
    }
    if (used == 16) {
        return false;
    }
    for (int i = used - 1; i >= gap; --i) {
        bytes[16 - used + i] = bytes[i];
    }
    __builtin_memset(bytes + gap, 0, 16 - used);
    return true;
}

/**
 * @brief Parse a numeric zone only for getaddrinfo. inet_pton accepts bare addresses.
 */
bool ScopedSix(const char* node, uint8_t* bytes, uint32_t& scope) noexcept {
    char     literal[INET6_ADDRSTRLEN];
    unsigned n = 0;
    while (node[n] && node[n] != '%') {
        if (n == sizeof(literal) - 1) {
            return false;
        }
        literal[n] = node[n];
        ++n;
    }
    if (!node[n]) {
        return inet_pton(AF_INET6, node, bytes) == 1;
    }
    literal[n]       = 0;
    const char* zone = node + n + 1;
    if (!*zone) {
        return false;
    }
    uint32_t value = 0;
    for (; *zone; ++zone) {
        const unsigned digit = static_cast<unsigned>(*zone - '0');
        if (digit > 9 || value > (UINT32_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    if (inet_pton(AF_INET6, literal, bytes) != 1) {
        return false;
    }
    scope = value;
    return true;
}

int SelectService(const char* name, int flags, Service& service) noexcept {
    if (!name) {
        return 0;
    }
    if (!*name) {
        return EAI_SERVICE;
    }
    for (const char* p = name; *p; ++p) {
        if (*p < '0' || *p > '9') {
            if (flags & AI_NUMERICSERV) {
                return EAI_NONAME;
            }
            for (const auto& entry : kServices) {
                if (MatchesText(name, entry.name_)) {
                    service = entry;
                    return 0;
                }
            }
            return EAI_SERVICE;
        }

        service.port_ = service.port_ * 10 + (*p - '0');
        if (service.port_ > 65535) {
            return EAI_SERVICE;
        }
    }
    return 0;
}

struct Result {
    /**
     * @brief Resolver entry retained until freeaddrinfo.
     */
    addrinfo info_;

    union {
        /**
         * @brief Inline storage for an IPv4 result.
         */
        sockaddr_in v4_;

        /**
         * @brief Inline storage for an IPv6 result.
         */
        sockaddr_in6 v6_;
    };
};

bool Local(const char* name) noexcept {
    constexpr char kLocal[] = "localhost";
    for (unsigned i = 0; i < sizeof(kLocal) - 1; ++i) {
        if ((name[i] | 32) != kLocal[i]) {
            return false;
        }
    }
    return !name[9] || (name[9] == '.' && !name[10]);
}
}  // namespace

extern "C" int inet_pton(int family, const char* text, void* address) noexcept {
    uint8_t bytes[16]{};
    if (family != AF_INET && family != AF_INET6) {
        errno = EAFNOSUPPORT;
        return -1;
    }
    if (!text || !address ||
        !(family == AF_INET ? ParseFour(text, bytes) : ParseSix(text, bytes))) {
        return 0;
    }
    __builtin_memcpy(address, bytes, family == AF_INET ? 4 : 16);
    return 1;
}

/**
 * @brief Format locally so a short output buffer remains untouched.
 */
extern "C" const char*
inet_ntop(int family, const void* address, char* text, socklen_t size) noexcept {
    if (family != AF_INET && family != AF_INET6) {
        errno = EAFNOSUPPORT;
        return nullptr;
    }
    if (!address || !text) {
        errno = EFAULT;
        return nullptr;
    }

    const auto* bytes = static_cast<const uint8_t*>(address);
    char        buffer[INET6_ADDRSTRLEN];
    unsigned    used   = 0;
    auto        number = [&](unsigned value, unsigned base) {
        char     digits[4];
        unsigned n = 0;
        do {
            digits[n++] = "0123456789abcdef"[value % base];
            value /= base;
        } while (value);
        while (n) {
            buffer[used++] = digits[--n];
        }
    };
    auto dotted = [&](const uint8_t* p) {
        for (unsigned i = 0; i < 4; ++i) {
            if (i) {
                buffer[used++] = '.';
            }
            number(p[i], 10);
        }
    };
    if (family == AF_INET) {
        dotted(bytes);
    } else {
        unsigned words[8];
        unsigned start = 8, best = 1, run = 0;
        for (unsigned i = 0; i < 8; ++i) {
            words[i] = bytes[2 * i] * 256u + bytes[2 * i + 1];
            run      = words[i] ? 0 : run + 1;
            if (run > best) {
                best  = run;
                start = i + 1 - run;
            }
        }
        for (unsigned i = 0; i < 8;) {
            if (i == start) {
                buffer[used++] = ':';
                buffer[used++] = ':';
                i += best;
                continue;
            }
            if (used && buffer[used - 1] != ':') {
                buffer[used++] = ':';
            }
            if (i == 6 && !start && best == 5 && words[5] == 0xffff) {
                dotted(bytes + 12);
                break;
            }
            number(words[i++], 16);
        }
    }
    if (size <= used) {
        errno = ENOSPC;
        return nullptr;
    }
    buffer[used] = 0;
    __builtin_memcpy(text, buffer, used + 1);
    return text;
}

extern "C" void freeaddrinfo(addrinfo* list) noexcept {
    while (list) {
        auto* next = list->ai_next;
        free(list);
        list = next;
    }
}

extern "C" int getaddrinfo(
    const char*     node,
    const char*     service,
    const addrinfo* hints,
    addrinfo**      result) noexcept {
    if (!result) {
        return EAI_FAIL;
    }
    *result = nullptr;
    const addrinfo defaults{};
    const auto&    h = hints ? *hints : defaults;
    if (h.ai_flags &
        ~(AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_NUMERICSERV | AI_V4MAPPED | AI_ALL)) {
        return EAI_BADFLAGS;
    }
    if ((!node && !service) || (node && !*node)) {
        return EAI_NONAME;
    }
    if (h.ai_family != AF_UNSPEC && h.ai_family != AF_INET && h.ai_family != AF_INET6) {
        return EAI_FAMILY;
    }
    if (h.ai_socktype && h.ai_socktype != SOCK_STREAM && h.ai_socktype != SOCK_DGRAM) {
        return EAI_SOCKTYPE;
    }
    Service selected{};
    if (int error = SelectService(service, h.ai_flags, selected)) {
        return error;
    }

    const bool stream   = (!h.ai_socktype || h.ai_socktype == SOCK_STREAM) &&
                          (!h.ai_protocol || h.ai_protocol == IPPROTO_TCP) &&
                          selected.type_ != SOCK_DGRAM;
    const bool datagram = (!h.ai_socktype || h.ai_socktype == SOCK_DGRAM) &&
                          (!h.ai_protocol || h.ai_protocol == IPPROTO_UDP) &&
                          selected.type_ != SOCK_STREAM;
    if (!stream && !datagram) {
        return EAI_SERVICE;
    }

    const bool  mapped = h.ai_family == AF_INET6 && (h.ai_flags & AI_V4MAPPED);
    DnsAnswers  four{DnsType::A}, six{DnsType::AAAA};
    uint32_t    scope         = 0;
    const char* canonicalName = node;
    if (!node || (!(h.ai_flags & AI_NUMERICHOST) && Local(node))) {
        if (node || !(h.ai_flags & AI_PASSIVE)) {
            four.bytes_[0][0] = 127;
            four.bytes_[0][3] = 1;
            six.bytes_[0][15] = 1;
        }
        four.count_ = six.count_ = 1;
    } else if (inet_pton(AF_INET, node, four.bytes_[0]) == 1) {
        four.count_ = 1;
    } else if (ScopedSix(node, six.bytes_[0], scope)) {
        six.count_ = 1;
    } else {
        if (h.ai_flags & AI_NUMERICHOST) {
            return EAI_NONAME;
        }
        uint32_t servers[kServers]{};
        ReadResolvers(servers);
        DnsResult a = DnsResult::NO_ADDRESS, aaaa = DnsResult::NO_ADDRESS;
        if (h.ai_family != AF_INET6) {
            a = ResolveDns(node, servers, kDnsPort, four);
        }
        if (h.ai_family != AF_INET && a != DnsResult::NO_NAME) {
            aaaa = ResolveDns(node, servers, kDnsPort, six);
        }
        if (mapped && aaaa != DnsResult::NO_NAME && (!six.count_ || (h.ai_flags & AI_ALL))) {
            a = ResolveDns(node, servers, kDnsPort, four);
        }
        if (!four.count_ && !six.count_) {
            return a == DnsResult::FAILURE || aaaa == DnsResult::FAILURE ||
                           a == DnsResult::TRUNCATED || aaaa == DnsResult::TRUNCATED
                       ? EAI_AGAIN
                       : EAI_NONAME;
        }
        canonicalName = four.count_ && !(mapped && six.count_) ? four.owner_ : six.owner_;
    }
    if (mapped && six.count_ && !(h.ai_flags & AI_ALL)) {
        four.count_ = 0;
    }
    size_t canonical = 0;
    if (canonicalName && (h.ai_flags & AI_CANONNAME)) {
        while (canonicalName[canonical]) {
            ++canonical;
        }
        ++canonical;
    }
    auto** tail = result;
    for (unsigned i = 0; i < four.count_ + six.count_; ++i) {
        const int family = !mapped && i < four.count_ ? AF_INET : AF_INET6;
        if (h.ai_family && h.ai_family != family) {
            continue;
        }

        constexpr int types[] = {SOCK_STREAM, SOCK_DGRAM};
        for (int type : types) {
            if (type == SOCK_STREAM ? !stream : !datagram) {
                continue;
            }

            auto* entry = static_cast<Result*>(calloc(1, sizeof(Result) + canonical));
            if (!entry) {
                freeaddrinfo(*result);
                *result = nullptr;
                return EAI_MEMORY;
            }

            auto& info       = entry->info_;
            info.ai_flags    = h.ai_flags;
            info.ai_family   = family;
            info.ai_socktype = type;
            info.ai_protocol = type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP;
            const auto port  = htons(selected.port_);
            if (family == AF_INET) {
                entry->v4_ = {AF_INET, port, {}, {}};
                __builtin_memcpy(&entry->v4_.sin_addr, four.bytes_[i], 4);
                info.ai_addr    = reinterpret_cast<sockaddr*>(&entry->v4_);
                info.ai_addrlen = sizeof(sockaddr_in);
            } else {
                entry->v6_  = {AF_INET6, port, 0, {}, scope};
                auto* bytes = entry->v6_.sin6_addr.s6_addr;
                if (mapped && i >= six.count_) {
                    bytes[10] = bytes[11] = 0xff;
                    __builtin_memcpy(bytes + 12, four.bytes_[i - six.count_], 4);
                } else {
                    __builtin_memcpy(bytes, six.bytes_[mapped ? i : i - four.count_], 16);
                }
                info.ai_addr    = reinterpret_cast<sockaddr*>(&entry->v6_);
                info.ai_addrlen = sizeof(sockaddr_in6);
            }
            if (canonical) {
                info.ai_canonname = reinterpret_cast<char*>(entry + 1);
                __builtin_memcpy(info.ai_canonname, canonicalName, canonical);
                canonical = 0;
            }
            *tail = &info;
            tail  = &info.ai_next;
        }
    }
    return *result ? 0 : EAI_NONAME;
}

extern "C" const char* gai_strerror(int status) noexcept {
    switch (status) {
    case 0:            return "Success";
    case EAI_BADFLAGS: return "Invalid address flags";
    case EAI_NONAME:   return "Unknown host or service";
    case EAI_AGAIN:    return "Temporary resolution failure";
    case EAI_FAIL:     return "Resolution failed";
    case EAI_FAMILY:   return "Unsupported address family";
    case EAI_SOCKTYPE: return "Unsupported socket type";
    case EAI_SERVICE:  return "Unsupported service";
    case EAI_MEMORY:   return "Out of memory";
    case EAI_OVERFLOW: return "Address output buffer too small";
    case EAI_SYSTEM:   return "System error";
    default:           return "Unknown address error";
    }
}
