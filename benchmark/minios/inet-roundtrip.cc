/**
 * @file inet-roundtrip.cc
 * @brief Host sanitizer checks for numeric address conversion with exact output limits.
 */

#include "user/include/arpa/inet.h"
#include "user/include/errno.h"

/**
 * @brief Provides a single-thread errno slot without linking the guest runtime.
 * @return Address of the test process error slot.
 */
extern "C" int* MiniOSErrno() noexcept {
    /*
     * No concurrent calls in this host-only driver.
     */
    static int error;
    return &error;
}

namespace {

/**
 * @brief Verifies exact-fit and one-byte-short output and parses the result.
 * @param family IP address family.
 * @param bytes Source address in network order.
 * @param width Source size in bytes.
 * @return True if all conversions preserve the expected data and sentinels.
 */
bool Check(int family, const uint8_t* bytes, unsigned width) noexcept {
    /*
     * Keep one sentinel byte beyond the maximum string length.
     */
    char text[INET6_ADDRSTRLEN + 1]{};
    if (!inet_ntop(family, bytes, text, INET6_ADDRSTRLEN)) {
        return false;
    }

    /*
     * Verify the parsed representation independently of output truncation checks.
     */
    const auto length = static_cast<socklen_t>(__builtin_strlen(text));
    uint8_t    parsed[16]{};
    if (inet_pton(family, text, parsed) != 1 || __builtin_memcmp(bytes, parsed, width)) {
        return false;
    }
    if (family == AF_INET) {
        /*
         * Compare bytes directly since the input need not be word-aligned.
         */
        const auto legacy = inet_addr(text);
        if (__builtin_memcmp(&legacy, bytes, 4)) {
            return false;
        }
    }
    if (length >= INET6_ADDRSTRLEN) {
        return false;
    }

    /*
     * The short write must not publish a partial prefix or touch the terminator.
     */
    char output[sizeof(text)];
    __builtin_memset(output, '!', sizeof(output));
    errno = 0;
    if (inet_ntop(family, bytes, output, length) || errno != ENOSPC) {
        return false;
    }
    for (char value : output) {
        if (value != '!') {
            return false;
        }
    }
    return inet_ntop(family, bytes, output, length + 1) == output &&
           !__builtin_memcmp(output, text, length + 1) && output[length + 1] == '!';
}
}  // namespace

/**
 * @brief Exercises every zero-word mask, including ties, and all IPv4 octet values.
 * @return Zero on success or one on the first disagreement.
 */
int main() {
    /*
     * Use reproducible nonzero words and vary the compression mask independently.
     */
    uint8_t bytes[16]{};
    for (unsigned seed = 0; seed < 256; ++seed) {
        for (unsigned mask = 0; mask < 256; ++mask) {
            for (unsigned i = 0; i < 8; ++i) {
                bytes[2 * i] = (mask & (1u << i)) ? 0 : static_cast<uint8_t>(seed + i);
                bytes[2 * i + 1] =
                    (mask & (1u << i)) ? 0 : static_cast<uint8_t>((seed * 17 + i) | 1);
            }
            if (!Check(AF_INET6, bytes, 16)) {
                return 1;
            }
            bytes[0] = static_cast<uint8_t>(seed);
            bytes[1] = static_cast<uint8_t>(mask);
            bytes[2] = static_cast<uint8_t>(255 - seed);
            bytes[3] = static_cast<uint8_t>(255 - mask);
            if (!Check(AF_INET, bytes, 4)) {
                return 1;
            }
        }
    }
    return 0;
}
