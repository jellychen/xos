/**
 * @file name.cc
 * @brief Implements the name hashes required by RFC 9562 UUID versions 3 and 5.
 */

#include "uuid.h"
#include "bytes.h"
#include "../numerics/sha1-block.h"

#include <algorithm>
#include <bit>

namespace XOS::Common {
namespace {

/**
 * @brief Fill and pad the namespace and name without constructing a concatenated message.
 * @tparam Compress Block compression callable.
 * @param domain UUID namespace bytes.
 * @param name Borrowed name bytes.
 * @param littleEndianLength Whether the message length uses MD5 little-endian encoding.
 * @param compress Callable consuming an exact 64-byte message block.
 */
template <class Compress>
void HashName(
    const UUID::Bytes& domain,
    std::string_view   name,
    bool               littleEndianLength,
    Compress&&         compress) noexcept {
    std::array<std::uint8_t, 64> block{};
    std::copy(domain.begin(), domain.end(), block.begin());
    const auto length     = (static_cast<std::uint64_t>(name.size()) + domain.size()) * 8;
    const auto firstCount = std::min(name.size(), block.size() - domain.size());
    auto       used       = domain.size() + firstCount;
    if (firstCount) {
        std::copy_n(
            reinterpret_cast<const std::uint8_t*>(name.data()),
            firstCount,
            block.data() + domain.size());
    }
    name.remove_prefix(firstCount);
    if (used == block.size()) {
        compress(std::span(block));
        used = 0;
    }
    while (name.size() >= block.size()) {
        compress(std::span<const std::uint8_t, 64>(
            reinterpret_cast<const std::uint8_t*>(name.data()), block.size()));
        name.remove_prefix(block.size());
    }
    if (!name.empty()) {
        std::copy_n(
            reinterpret_cast<const std::uint8_t*>(name.data()), name.size(), block.data() + used);
        used += name.size();
    }
    block[used++] = 0x80;
    std::fill(block.begin() + used, block.end(), 0);
    if (used > 56) {
        compress(std::span(block));
        block.fill(0);
    }
    Detail::WriteUuidField(std::span(block).template last<8>(), length);
    if (littleEndianLength) {
        std::reverse(block.begin() + 56, block.end());
    }
    compress(std::span(block));
}

/**
 * @brief Compress one MD5 block for the UUID v3 format.
 * @param state Four MD5 chaining words.
 * @param block Exact input block.
 */
void Md5Block(
    std::array<std::uint32_t, 4>&     state,
    std::span<const std::uint8_t, 64> block) noexcept {
    // RFC 1321 uses the low 32 bits of floor(2**32 * abs(sin(i + 1))).
    static constexpr std::uint32_t kSine[]{
        0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU, 0xf57c0fafU, 0x4787c62aU, 0xa8304613U,
        0xfd469501U, 0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU, 0x6b901122U, 0xfd987193U,
        0xa679438eU, 0x49b40821U, 0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU, 0xd62f105dU,
        0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U, 0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
        0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU, 0xfffa3942U, 0x8771f681U, 0x6d9d6122U,
        0xfde5380cU, 0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U, 0x289b7ec6U, 0xeaa127faU,
        0xd4ef3085U, 0x04881d05U, 0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U, 0xf4292244U,
        0x432aff97U, 0xab9423a7U, 0xfc93a039U, 0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
        0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U, 0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU,
        0xeb86d391U,
    };
    static constexpr int kShift[4][4]{
        {7, 12, 17, 22},
        {5,  9, 14, 20},
        {4, 11, 16, 23},
        {6, 10, 15, 21}
    };
    std::array<std::uint32_t, 16> words;
    for (std::size_t index = 0; index < words.size(); ++index) {
        const auto unit = block.subspan(index * 4, 4);
        words[index]    = std::uint32_t{unit[0]} | (std::uint32_t{unit[1]} << 8) |
                       (std::uint32_t{unit[2]} << 16) | (std::uint32_t{unit[3]} << 24);
    }
    auto [a, b, c, d] = state;
    for (unsigned round = 0; round < 64; ++round) {
        std::uint32_t mix;
        unsigned      index;
        const auto    group = round / 16;
        switch (group) {
        case 0:
            mix   = (b & c) | (~b & d);
            index = round;
            break;
        case 1:
            mix   = (d & b) | (~d & c);
            index = (5 * round + 1) % 16;
            break;
        case 2:
            mix   = b ^ c ^ d;
            index = (3 * round + 5) % 16;
            break;
        default:
            mix   = c ^ (b | ~d);
            index = (7 * round) % 16;
            break;
        }
        const auto next =
            b + std::rotl(a + mix + kSine[round] + words[index], kShift[group][round % 4]);
        a = d;
        d = c;
        c = b;
        b = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

}  // namespace

/**
 * @brief Encode the MD5 name digest as a version 3 UUID.
 * @param nameSpace Borrowed namespace.
 * @param name Borrowed name bytes.
 * @return Deterministic namespace UUID.
 */
UUID Uuid3(const UUID& nameSpace, std::string_view name) noexcept {
    std::array<std::uint32_t, 4> state{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    HashName(nameSpace.GetBytes(), name, true, [&state](auto block) { Md5Block(state, block); });
    UUID::Bytes bytes;
    for (std::size_t index = 0; index < state.size(); ++index) {
        auto word = state[index];
        for (std::size_t offset = 0; offset < 4; ++offset) {
            bytes[index * 4 + offset] = static_cast<std::uint8_t>(word);
            word >>= 8;
        }
    }
    return UUID(bytes).WithVersion(3).GetValue();
}

/**
 * @brief Encode the first 128 bits of the SHA-1 name digest as a version 5 UUID.
 * @param nameSpace Borrowed namespace.
 * @param name Borrowed name bytes.
 * @return Deterministic namespace UUID.
 */
UUID Uuid5(const UUID& nameSpace, std::string_view name) noexcept {
    std::array<std::uint32_t, 5> state{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    HashName(nameSpace.GetBytes(), name, false, [&state](auto block) {
        Detail::Sha1Block(state, block);
    });
    UUID::Bytes bytes;
    for (std::size_t index = 0; index < 4; ++index) {
        Detail::WriteUuidField(std::span(bytes).subspan(index * 4, 4), state[index]);
    }
    return UUID(bytes).WithVersion(5).GetValue();
}

}  // namespace XOS::Common
