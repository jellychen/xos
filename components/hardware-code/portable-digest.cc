/**
 * @file portable-digest.cc
 * @brief Allocation-free FIPS 180-4 SHA-256 for targets without native Crypto.
 */

#include "hardware-code.h"

#include <algorithm>
#include <bit>

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Eight big-endian digest words represented in host arithmetic.
 */
using State = std::array<std::uint32_t, 8>;

/**
 * @brief Applies the SHA-256 compression function to one complete block.
 * @param state Running digest updated in place.
 * @param block Exactly 64 borrowed message bytes.
 */
void Compress(State& state, std::span<const std::uint8_t, 64> block) noexcept {
    /*
     * FIPS 180-4 section 4.2.2 round constants in schedule order.
     */
    constexpr std::uint32_t kRound[] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};

    /*
     * Load unaligned input bytewise before expanding the 16 initial words.
     */
    std::uint32_t words[64];
    for (unsigned i = 0; i < 16; ++i) {
        words[i] = (std::uint32_t{block[4 * i]} << 24) | (block[4 * i + 1] << 16) |
                   (block[4 * i + 2] << 8) | block[4 * i + 3];
    }
    for (unsigned i = 16; i < 64; ++i) {
        /*
         * The small sigma functions operate on the two delayed schedule words.
         */
        const auto x = words[i - 15];
        const auto y = words[i - 2];
        words[i] = words[i - 16] + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3)) + words[i - 7] +
                   (std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10));
    }

    /*
     * Keep the original chaining value intact until all rounds finish.
     */
    auto [a, b, c, d, e, f, g, h] = state;
    for (unsigned i = 0; i < 64; ++i) {
        /*
         * Unsigned word additions wrap modulo 2^32 as required by SHA-256.
         */
        const auto first = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) +
                           ((e & f) ^ (~e & g)) + kRound[i] + words[i];
        const auto second =
            (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + first;
        d = c;
        c = b;
        b = a;
        a = first + second;
    }
    state = {
        state[0] + a,
        state[1] + b,
        state[2] + c,
        state[3] + d,
        state[4] + e,
        state[5] + f,
        state[6] + g,
        state[7] + h};
}
}

/**
 * @brief Computes a digest with at most one buffered block.
 * @param input Borrowed message shorter than 2^64 bits.
 * @param output Destination for the big-endian digest.
 * @return False if the bit length cannot be represented.
 */
bool ComputeSha256(std::span<const std::uint8_t> input, Code& output) noexcept {
    if (std::uint64_t{input.size()} > UINT64_MAX / 8) {
        return false;
    }

    /*
     * Save the original bit count before consuming whole message blocks.
     */
    const std::uint64_t bits  = std::uint64_t{input.size()} * 8;
    State               state = {
        0x6a09e667,
        0xbb67ae85,
        0x3c6ef372,
        0xa54ff53a,
        0x510e527f,
        0x9b05688c,
        0x1f83d9ab,
        0x5be0cd19};
    while (input.size() >= 64) {
        Compress(state, input.first<64>());
        input = input.subspan(64);
    }

    /*
     * Spill padding to a second block when the length field would overlap it.
     */
    std::array<std::uint8_t, 64> tail{};
    std::copy(input.begin(), input.end(), tail.begin());
    tail[input.size()] = 0x80;
    if (input.size() >= 56) {
        Compress(state, tail);
        tail.fill(0);
    }
    for (unsigned i = 0; i < 8; ++i) {
        tail[63 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
    }
    Compress(state, tail);
    for (unsigned i = 0; i < 32; ++i) {
        output[i] = static_cast<std::uint8_t>(state[i / 4] >> (24 - 8 * (i % 4)));
    }
    return true;
}
}
