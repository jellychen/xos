/**
 * @file digest.cc
 * @brief Implements allocation-free SHA-1 padding and digest serialization.
 */

#include "digest.h"

#include "../../common/numerics/sha1-block.h"

#include <cstring>

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#include <limits>
#endif

namespace XOS::Torrent::Detail {

namespace {

/**
 * @brief Hashes data directly in the caller's buffer and pads the last one or two blocks.
 * @param bytes Borrowed binary data.
 * @return Digest in wire byte order.
 */
Digest Sha1Portable(std::string_view bytes) noexcept {
    std::array<std::uint32_t, 5> state = {
        0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    const auto totalBits = static_cast<std::uint64_t>(bytes.size()) * 8;
    while (bytes.size() >= 64) {
        Common::Detail::Sha1Block(
            state,
            std::span<const std::uint8_t, 64>(
                reinterpret_cast<const std::uint8_t*>(bytes.data()), 64));
        bytes.remove_prefix(64);
    }
    std::array<std::uint8_t, 64> last{};
    if (!bytes.empty()) {
        std::memcpy(last.data(), bytes.data(), bytes.size());
    }
    last[bytes.size()] = 0x80;
    if (bytes.size() >= 56) {
        Common::Detail::Sha1Block(state, last);
        last.fill(0);
    }
    for (unsigned i = 0; i < 8; ++i) {
        last[63 - i] = static_cast<std::uint8_t>(totalBits >> (8 * i));
    }
    Common::Detail::Sha1Block(state, last);

    Digest digest;
    for (unsigned i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<char>(state[i / 4] >> (24 - 8 * (i % 4)));
    }
    return digest;
}

}

/**
 * @brief Computes the legacy SHA-1 digest required by the BitTorrent v1 wire format.
 * @param bytes Borrowed data to hash.
 * @return Digest bytes in network order.
 */
Digest Sha1(std::string_view bytes) noexcept {
#if defined(__APPLE__)
    if (bytes.size() <= std::numeric_limits<CC_LONG>::max()) {
        Digest      digest;
        const void* input = bytes.empty() ? "" : bytes.data();
        // The v1 protocol fixes the hash algorithm. This is an interoperability check.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        const auto* result = CC_SHA1(
            input,
            static_cast<CC_LONG>(bytes.size()),
            reinterpret_cast<unsigned char*>(digest.data()));
#pragma clang diagnostic pop
        if (result != nullptr) {
            return digest;
        }
    }
#endif
    return Sha1Portable(bytes);
}

}
