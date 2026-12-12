/**
 * @file random.h
 * @brief Cryptographically secure random data and comparison.
 */

#ifndef XOS_CRYPTO_RANDOM_H
#define XOS_CRYPTO_RANDOM_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "bytes.h"

#include <string>

namespace XOS::Crypto {

/**
 * @brief Generates random bytes using the operating system seeded OpenSSL DRBG.
 * @param size Number of bytes, up to INT_MAX.
 * @return Random bytes.
 */
[[nodiscard]] Bytes RandomBytes(std::size_t size);

/**
 * @brief Fills a caller-owned buffer with random bytes.
 * @param buffer Buffer to modify.
 * @param offset First byte to modify.
 * @param size Number of bytes, or std::dynamic_extent for the remainder.
 * @return The original buffer.
 */
std::span<std::uint8_t> RandomFillSync(
    std::span<std::uint8_t> buffer,
    std::size_t             offset = 0,
    std::size_t             size   = std::dynamic_extent);

/**
 * @brief Samples a uniform integer from a half-open interval.
 * @param min Inclusive lower bound, defaulting to zero in the one-argument overload.
 * @param max Exclusive upper bound. The range width must be less than 2^48.
 * @return Uniformly distributed integer.
 */
[[nodiscard]] std::int64_t RandomInt(std::int64_t min, std::int64_t max);

/**
 * @brief Samples from zero up to an exclusive bound.
 * @param max Exclusive upper bound.
 * @return Uniformly distributed integer.
 */
[[nodiscard]] inline std::int64_t RandomInt(std::int64_t max) {
    return RandomInt(0, max);
}

/**
 * @brief Generates an RFC 9562 version 4 UUID.
 * @return Lowercase hyphenated UUID.
 */
[[nodiscard]] std::string RandomUUID();

/**
 * @brief Generates an RFC 9562 version 7 UUID.
 * @return Lowercase hyphenated UUID containing a millisecond timestamp.
 */
[[nodiscard]] std::string RandomUUIDv7();

/**
 * @brief Fills a WebCrypto-sized buffer, limited to 65,536 bytes.
 * @param buffer Byte representation of the caller's integer array.
 * @return The original buffer.
 */
std::span<std::uint8_t> GetRandomValues(std::span<std::uint8_t> buffer);

/**
 * @brief Compares two equally sized buffers in constant time with respect to their contents.
 * @param first First binary value.
 * @param second Second binary value.
 * @return True when all bytes match.
 * @throws std::invalid_argument If the lengths differ.
 */
[[nodiscard]] bool TimingSafeEqual(ByteView first, ByteView second);

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
