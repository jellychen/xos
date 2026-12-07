/**
 * @file random.cc
 * @brief Random byte generation, unbiased sampling, and UUID formatting.
 */

#include "random.h"

#include "openssl-support.h"

#include <array>
#include <chrono>
#include <stdexcept>

#include <openssl/crypto.h>
#include <openssl/rand.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Formats UUID bytes in RFC 9562 textual form.
 * @param bytes UUID in network byte order.
 * @return Lowercase hyphenated UUID.
 */
std::string FormatUuid(const std::array<std::uint8_t, 16>& bytes) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string    text;
    text.reserve(36);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            text.push_back('-');
        }
        text.push_back(kHex[bytes[index] >> 4]);
        text.push_back(kHex[bytes[index] & 15]);
    }
    return text;
}

}  // namespace

/**
 * @brief Allocates and fills an owned byte buffer.
 * @param size Requested byte count.
 * @return Random data.
 */
Bytes RandomBytes(std::size_t size) {
    static_cast<void>(Detail::IntSize(size));
    Bytes output(size);
    RandomFillSync(output);
    return output;
}

/**
 * @brief Fills a validated subrange without changing the surrounding bytes.
 * @param buffer Whole destination.
 * @param offset First byte to modify.
 * @param size Number of bytes or a request for the remainder.
 * @return Whole destination.
 */
std::span<std::uint8_t>
RandomFillSync(std::span<std::uint8_t> buffer, std::size_t offset, std::size_t size) {
    if (offset > buffer.size()) {
        throw std::out_of_range("random fill offset exceeds the buffer");
    }
    if (size == std::dynamic_extent) {
        size = buffer.size() - offset;
    }
    if (size > buffer.size() - offset) {
        throw std::out_of_range("random fill size exceeds the buffer");
    }
    if (size != 0) {
        Detail::Begin();
        Detail::Check(RAND_bytes_ex(nullptr, buffer.data() + offset, size, 0), "random bytes");
    }
    return buffer;
}

/**
 * @brief Discards the incomplete bucket of the 48-bit sample space.
 * @param min Inclusive minimum.
 * @param max Exclusive maximum.
 * @return Unbiased random integer.
 */
std::int64_t RandomInt(std::int64_t min, std::int64_t max) {
    constexpr std::uint64_t kSampleSpace = std::uint64_t{1} << 48;
    constexpr std::int64_t  kSafeInteger = (std::int64_t{1} << 53) - 1;
    if (min < -kSafeInteger || max > kSafeInteger || min >= max ||
        static_cast<std::uint64_t>(max - min) >= kSampleSpace) {
        throw std::invalid_argument("invalid random integer range");
    }
    const auto width  = static_cast<std::uint64_t>(max - min);
    const auto cutoff = kSampleSpace - kSampleSpace % width;
    for (;;) {
        std::array<std::uint8_t, 6> bytes;
        RandomFillSync(bytes);
        std::uint64_t candidate = 0;
        for (auto byte : bytes) {
            candidate = (candidate << 8) | byte;
        }
        if (candidate < cutoff) {
            return min + static_cast<std::int64_t>(candidate % width);
        }
    }
}

/**
 * @brief Sets the version and variant on a random UUID.
 * @return Version 4 UUID.
 */
std::string RandomUUID() {
    std::array<std::uint8_t, 16> bytes;
    RandomFillSync(bytes);
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    return FormatUuid(bytes);
}

/**
 * @brief Combines the current Unix timestamp with fresh random bytes.
 * @return Version 7 UUID.
 */
std::string RandomUUIDv7() {
    std::array<std::uint8_t, 16> bytes;
    RandomFillSync(bytes);
    const auto time =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::system_clock::now().time_since_epoch())
                                       .count());
    for (std::size_t index = 0; index < 6; ++index) {
        bytes[index] = static_cast<std::uint8_t>(time >> (8 * (5 - index)));
    }
    bytes[6] = (bytes[6] & 0x0f) | 0x70;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    return FormatUuid(bytes);
}

/**
 * @brief Checks the WebCrypto byte quota before filling the array.
 * @param buffer Destination bytes.
 * @return The destination.
 */
std::span<std::uint8_t> GetRandomValues(std::span<std::uint8_t> buffer) {
    if (buffer.size() > 65536) {
        throw std::length_error("random values exceed the WebCrypto 65536-byte quota");
    }
    return RandomFillSync(buffer);
}

/**
 * @brief Delegates equal-length comparison to OpenSSL's constant-time primitive.
 * @param first First value.
 * @param second Second value.
 * @return True when the byte sequences match.
 */
bool TimingSafeEqual(ByteView first, ByteView second) {
    if (first.size() != second.size()) {
        throw std::invalid_argument("timing-safe comparison requires equal lengths");
    }
    return CRYPTO_memcmp(Detail::Data(first), Detail::Data(second), first.size()) == 0;
}

}  // namespace XOS::Crypto
