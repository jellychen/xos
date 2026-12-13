/**
 * @file name-info.cc
 * @brief Reverse socket address and service resolution.
 */

#include "user/include/netdb.h"

#include "kernel/text.h"
#include "user/dns-client.h"
#include "user/include/arpa/inet.h"
#include "user/network-service.h"

namespace {

using XOS::MiniOS::Detail::CopyText;
using namespace XOS::MiniOS::User;

/**
 * @brief Append an unsigned decimal value and return its terminator.
 */
char* Decimal(char* output, uint32_t value) noexcept {
    char     digits[10];
    unsigned count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value);
    while (count) {
        *output++ = digits[--count];
    }
    *output = 0;
    return output;
}

/**
 * @brief Translate a network-order address into a reverse DNS question.
 */
int Reverse(int family, const uint8_t* bytes, char (&host)[kDnsNameBytes]) noexcept {
    if (family == AF_INET6) {
        unsigned zeros = 0;
        while (zeros < 16 && !bytes[zeros]) {
            ++zeros;
        }
        if (zeros == 15 && bytes[15] == 1) {
            CopyText(host, "localhost");
            return 0;
        }
        if (zeros == 10 && bytes[10] == 255 && bytes[11] == 255) {
            family = AF_INET;
            bytes += 12;
        }
    }
    if (family == AF_INET && bytes[0] == 127 && !bytes[1] && !bytes[2] && bytes[3] == 1) {
        CopyText(host, "localhost");
        return 0;
    }
#if defined(MINIOS_FOREGROUND_USER)
    /*
     * Unknown names use numeric fallback unless the caller requires a name.
     */
    return EAI_NONAME;
#else
    char  question[80];
    char* out = question;
    if (family == AF_INET) {
        for (unsigned i = 4; i; --i) {
            out    = Decimal(out, bytes[i - 1]);
            *out++ = '.';
        }
        CopyText(out, "in-addr.arpa");
    } else {
        constexpr char hex[] = "0123456789abcdef";
        for (unsigned i = 16; i; --i) {
            *out++ = hex[bytes[i - 1] & 15];
            *out++ = '.';
            *out++ = hex[bytes[i - 1] >> 4];
            *out++ = '.';
        }
        CopyText(out, "ip6.arpa");
    }
    uint32_t servers[kServers]{};
    ReadResolvers(servers);
    DnsAnswers reply{DnsType::PTR};
    switch (ResolveDns(question, servers, kDnsPort, reply)) {
    case DnsResult::ANSWER:     CopyText(host, reply.owner_); return 0;
    case DnsResult::NO_NAME:
    case DnsResult::NO_ADDRESS: return EAI_NONAME;
    default:                    return EAI_AGAIN;
    }
#endif
}

/**
 * @brief Check the full result including its terminator before publishing it.
 */
bool Fits(const char* text, socklen_t size) noexcept {
    for (socklen_t i = 0; i < size; ++i) {
        if (!text[i]) {
            return true;
        }
    }
    return false;
}
}  // namespace

extern "C" int getnameinfo(
    const sockaddr* address,
    socklen_t       length,
    char*           host,
    socklen_t       hostLength,
    char*           service,
    socklen_t       serviceLength,
    int             flags) noexcept {
    if (flags & ~(NI_NUMERICHOST | NI_NUMERICSERV | NI_NAMEREQD | NI_NOFQDN | NI_DGRAM)) {
        return EAI_BADFLAGS;
    }

    const bool wantHost    = host && hostLength;
    const bool wantService = service && serviceLength;
    if (!wantHost && !wantService) {
        return EAI_NONAME;
    }
    if (!address || length < sizeof(sa_family_t)) {
        return EAI_FAMILY;
    }
    sa_family_t family;
    __builtin_memcpy(&family, address, sizeof(family));
    uint8_t  bytes[16];
    unsigned port;
    uint32_t scope = 0;
    if (family == AF_INET && length >= sizeof(sockaddr_in)) {
        sockaddr_in v4;
        __builtin_memcpy(&v4, address, sizeof(v4));
        __builtin_memcpy(bytes, &v4.sin_addr, 4);
        port = ntohs(v4.sin_port);
    } else if (family == AF_INET6 && length >= sizeof(sockaddr_in6)) {
        sockaddr_in6 v6;
        __builtin_memcpy(&v6, address, sizeof(v6));
        __builtin_memcpy(bytes, &v6.sin6_addr, 16);
        port  = ntohs(v6.sin6_port);
        scope = v6.sin6_scope_id;
    } else {
        return EAI_FAMILY;
    }
    char        number[6];
    const char* label = nullptr;
    if (wantService) {
        if (!(flags & NI_NUMERICSERV)) {
            const int type = flags & NI_DGRAM ? SOCK_DGRAM : SOCK_STREAM;
            for (const auto& entry : kServices) {
                if (entry.port_ == port && (!entry.type_ || entry.type_ == type)) {
                    label = entry.name_;
                    break;
                }
            }
        }
        if (!label) {
            Decimal(number, port);
            label = number;
        }
        if (!Fits(label, serviceLength)) {
            return EAI_OVERFLOW;
        }
    }
    char name[kDnsNameBytes];
    if (wantHost) {
        /*
         * The only local name is already unqualified. Remote PTR names stay intact.
         */
        const int error = flags & NI_NUMERICHOST ? EAI_NONAME : Reverse(family, bytes, name);
        if (error) {
            if (flags & NI_NAMEREQD) {
                return error;
            }
            if (!inet_ntop(family, bytes, name, sizeof(name))) {
                return EAI_SYSTEM;
            }
            if (scope) {
                char* end = name;
                while (*end) {
                    ++end;
                }
                *end++ = '%';
                Decimal(end, scope);
            }
        }
        if (!Fits(name, hostLength)) {
            return EAI_OVERFLOW;
        }
        CopyText(host, name);
    }
    if (wantService) {
        CopyText(service, label);
    }
    return 0;
}
