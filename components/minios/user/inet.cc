/**
 * @file inet.cc
 * @brief Network byte order and allocation-free Internet address conversion.
 */

#include "user/include/arpa/inet.h"
#include "user/include/errno.h"

/**
 * @brief Shared wildcard and loopback values have external C linkage across translation units.
 */
extern "C" const in6_addr in6addr_any      = IN6ADDR_ANY_INIT;
extern "C" const in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

/**
 * @brief Converts a 16-bit word from host to network byte order.
 * @param value Word in host order.
 * @return Word in network order.
 */
extern "C" uint16_t htons(uint16_t value) noexcept {
    if constexpr (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) {
        return value;
    }
    return __builtin_bswap16(value);
}

/**
 * @brief Converts a 32-bit word from host to network byte order.
 * @param value Word in host order.
 * @return Word in network order.
 */
extern "C" uint32_t htonl(uint32_t value) noexcept {
    if constexpr (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) {
        return value;
    }
    return __builtin_bswap32(value);
}

/**
 * @brief Converts a 16-bit word from network to host byte order.
 * @param value Word in network order.
 * @return Word in host order.
 */
extern "C" uint16_t ntohs(uint16_t value) noexcept {
    return htons(value);
}

/**
 * @brief Converts a 32-bit word from network to host byte order.
 * @param value Word in network order.
 * @return Word in host order.
 */
extern "C" uint32_t ntohl(uint32_t value) noexcept {
    return htonl(value);
}

namespace {

/**
 * @brief Parses exactly four decimal octets.
 * @param p Start of the literal.
 * @param bytes Four bytes of scratch space.
 * @return True for a complete address.
 */
bool ParseFour(const char* p, uint8_t* bytes) noexcept {
    for (int i = 0; i < 4; ++i) {
        /*
         * Bound the current component before committing its numeric value.
         */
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
 * @brief Expands a single compression gap after validating the IPv6 suffix.
 * @param p Start of the literal.
 * @param bytes Sixteen bytes of scratch space.
 * @return True for a complete address.
 */
bool ParseSix(const char* p, uint8_t* bytes) noexcept {
    /*
     * Count parsed bytes and remember the first compressed byte, if any.
     */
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

        /*
         * Bound the current component before committing its numeric value.
         */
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
 * @brief Reads one base-prefixed IPv4 component without integer wraparound.
 * @param text Cursor advanced to the separator or end on success.
 * @param value Parsed unsigned component.
 * @return False for missing digits, invalid digits or overflow.
 */
bool Component(const char*& text, uint32_t& value) noexcept {
    /*
     * A leading zero counts as an octal digit, but a hex prefix needs a following digit.
     */
    unsigned base = 10;
    if (*text == '0') {
        base = 8;
        if (text[1] == 'x' || text[1] == 'X') {
            text += 2;
            base = 16;
        }
    }

    /*
     * Precompute the largest prefix that can accept one more digit.
     */
    const char*    start = text;
    const uint32_t limit = base == 10  ? UINT32_MAX / 10
                           : base == 8 ? UINT32_MAX / 8
                                       : UINT32_MAX / 16;
    value                = 0;
    while (*text && *text != '.') {
        /*
         * Fold ASCII hex letters without locale-dependent conversions.
         */
        const unsigned lower = static_cast<unsigned char>(*text) | 32u;
        const unsigned digit =
            lower >= 'a' && lower <= 'f'
                ? lower - 'a' + 10
                : (*text >= '0' && *text <= '9' ? static_cast<unsigned>(*text - '0') : 16u);
        if (digit >= base || value > limit || (base == 10 && value == limit && digit > 5)) {
            return false;
        }
        value = value * base + digit;
        ++text;
    }
    return text != start;
}
}  // namespace

/**
 * @brief Parses a legacy IPv4 literal with one to four components.
 * @param text Decimal, octal or hexadecimal components.
 * @return Network-order address or INADDR_NONE for invalid input.
 */
extern "C" in_addr_t inet_addr(const char* text) noexcept {
    /*
     * Each non-final component consumes one high byte. The final one takes all remaining bits.
     */
    uint32_t address = 0;
    unsigned shift   = 24;
    uint32_t part    = 0;
    while (text && Component(text, part)) {
        if (!*text) {
            return part <= (UINT32_MAX >> (24 - shift)) ? htonl(address | part) : INADDR_NONE;
        }
        if (!shift || part > 255) {
            break;
        }
        address |= part << shift;
        shift -= 8;
        ++text;
    }
    return INADDR_NONE;
}

/**
 * @brief Formats an IPv4 address in dotted decimal.
 * @param address Network-order IPv4 address.
 * @return Borrowed static storage replaced by the next call.
 */
extern "C" char* inet_ntoa(in_addr address) noexcept {
    /*
     * Only this legacy entry point shares its result between calls.
     */
    static char buffer[INET_ADDRSTRLEN];
    return inet_ntop(AF_INET, &address, buffer, sizeof(buffer)) ? buffer : nullptr;
}

/**
 * @brief Parses a strict IPv4 or IPv6 literal.
 * @param family AF_INET or AF_INET6.
 * @param text NUL-terminated literal without a zone suffix.
 * @param address Destination for four or sixteen network-order bytes.
 * @return One on success, zero for malformed text or minus one for an unsupported family.
 */
extern "C" int inet_pton(int family, const char* text, void* address) noexcept {
    /*
     * A failed conversion must leave the caller buffer untouched.
     */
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
 * @brief Formats an Internet address without modifying short output buffers.
 * @param family AF_INET or AF_INET6.
 * @param address Four or sixteen network-order bytes.
 * @param text Caller-owned output buffer.
 * @param size Buffer capacity including the terminator.
 * @return The output buffer on success or null with errno set.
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

    /*
     * Assemble digits locally and commit only after checking the final length.
     */
    const auto* bytes = static_cast<const uint8_t*>(address);
    char        buffer[INET6_ADDRSTRLEN];
    unsigned    used   = 0;
    auto        number = [&]<unsigned base>(unsigned value) {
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
            number.template operator()<10>(p[i]);
        }
    };
    if (family == AF_INET) {
        dotted(bytes);
    } else {
        /*
         * Select the leftmost longest zero run of at least two words.
         */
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
            number.template operator()<16>(words[i++]);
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
