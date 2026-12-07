/**
 * @file sha1-block.h
 * @brief Supplies the SHA-1 block transform for formats that require compatibility.
 */

#ifndef COMMON_NUMERICS_SHA1_BLOCK_H
#define COMMON_NUMERICS_SHA1_BLOCK_H

#include <array>
#include <bit>
#include <cstdint>
#include <span>

namespace XOS::Common::Detail {

/**
 * @brief Compress one SHA-1 block for protocol formats that require SHA-1.
 * @param state Five SHA-1 chaining words.
 * @param block Exact input block.
 */
inline void Sha1Block(
    std::array<std::uint32_t, 5>&     state,
    std::span<const std::uint8_t, 64> block) noexcept {
    std::array<std::uint32_t, 80> words;
    for (std::size_t index = 0; index < 16; ++index) {
        const auto word = block.subspan(index * 4, 4);
        words[index]    = (std::uint32_t{word[0]} << 24) | (std::uint32_t{word[1]} << 16) |
                       (std::uint32_t{word[2]} << 8) | word[3];
    }
    for (std::size_t index = 16; index < words.size(); ++index) {
        words[index] = std::rotl(
            words[index - 3] ^ words[index - 8] ^ words[index - 14] ^ words[index - 16], 1);
    }
    constexpr std::uint32_t kConstant[]{0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
    auto [a, b, c, d, e] = state;
    for (unsigned round = 0; round < 80; ++round) {
        const auto group = round / 20;
        const auto blend = group == 0   ? ((b & c) | (~b & d))
                           : group == 2 ? ((b & c) | (b & d) | (c & d))
                                        : (b ^ c ^ d);
        const auto next  = std::rotl(a, 5) + blend + e + words[round] + kConstant[group];
        e                = d;
        d                = c;
        c                = std::rotl(b, 30);
        b                = a;
        a                = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_NUMERICS_SHA1_BLOCK_H
