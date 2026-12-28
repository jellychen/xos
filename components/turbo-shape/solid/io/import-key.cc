/**
 * @file import-key.cc
 * @brief Computes SolidCraft SCSTEPI4 lookup keys from exact STEP source bytes.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#include "import-store.h"

#include "solid/runtime/runtime.h"

#include <array>
#include <bit>
#include <charconv>
#include <cstring>
#include <limits>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Lowercase digits used by the JSON serializer and both digests.
 */
constexpr char kHex[] = "0123456789abcdef";

/**
 * @brief Updates the SHA-256 checksum with one complete block in network order.
 * @param state Eight running digest words.
 * @param block Exactly 64 input bytes, with no alignment requirement.
 */
void Compress(std::array<std::uint32_t, 8>& state, const unsigned char* block) noexcept {
    /*
     * FIPS 180-4 round constants in iteration order. All arithmetic wraps at 32 bits.
     */
    constexpr std::uint32_t kConstants[] = {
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
     * The eight working registers start at the previous block state. The message
     * schedule needs only its last 16 words, including the outgoing word at i mod 16.
     */
    auto [a, b, c, d, e, f, g, h] = state;
    std::array<std::uint32_t, 16> words;
    for (std::size_t i = 0; i < 64; ++i) {
        auto& word = words[i & 15];
        if (i < 16) {
            const auto* p = block + 4 * i;
            word          = (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
                   (std::uint32_t(p[2]) << 8) | p[3];
        } else {
            const auto x = words[(i - 15) & 15];
            const auto y = words[(i - 2) & 15];
            word += (std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3)) + words[(i - 7) & 15] +
                    (std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10));
        }
        const auto choose   = (e & f) ^ (~e & g);
        const auto majority = (a & b) ^ (a & c) ^ (b & c);
        const auto t        = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + choose +
                       kConstants[i] + word;
        const auto u = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + majority;
        h            = g;
        g            = f;
        f            = e;
        e            = d + t;
        d            = c;
        c            = b;
        b            = a;
        a            = t + u;
    }
    const std::array work{a, b, c, d, e, f, g, h};
    for (std::size_t i = 0; i < work.size(); ++i) {
        state[i] += work[i];
    }
}

/**
 * @brief Computes the lowercase SHA-256 checksum without copying the source.
 * @param input Unmodified source bytes or the serialized lookup descriptor.
 * @return 64 lowercase digits.
 */
std::string Digest(std::string_view input) {
    /*
     * SHA-256 initial values and the original length in bits, before padding.
     */
    std::array<std::uint32_t, 8> state{
        0x6a09e667,
        0xbb67ae85,
        0x3c6ef372,
        0xa54ff53a,
        0x510e527f,
        0x9b05688c,
        0x1f83d9ab,
        0x5be0cd19};
    const auto bits = static_cast<std::uint64_t>(input.size()) * 8;
    while (input.size() >= 64) {
        Compress(state, reinterpret_cast<const unsigned char*>(input.data()));
        input.remove_prefix(64);
    }

    /*
     * The final eight bytes store the big-endian bit count. A remainder of at least
     * 56 bytes forces a second padding block even for a one-byte delimiter.
     */
    std::array<unsigned char, 128> tail{};
    if (!input.empty()) {
        std::memcpy(tail.data(), input.data(), input.size());
    }
    tail[input.size()] = 0x80;
    const auto size    = input.size() < 56 ? 64u : 128u;
    for (unsigned i = 0; i < 8; ++i) {
        tail[size - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    }
    Compress(state, tail.data());
    if (size == 128) {
        Compress(state, tail.data() + 64);
    }
    std::string hex(64, '0');
    for (std::size_t i = 0; i < hex.size(); ++i) {
        hex[i] = kHex[(state[i / 8] >> (28 - 4 * (i % 8))) & 15];
    }
    return hex;
}

/**
 * @brief Escapes an identity in the compact JSON spelling used by the original key.
 * @param out Descriptor receiving the string contents without the enclosing quotes.
 * @param identity UTF-8 identity including any control characters.
 */
void AppendIdentity(std::string& out, std::string_view identity) {
    for (const unsigned char c : identity) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 32) {
                out += "\\u00";
                out += kHex[c >> 4];
                out += kHex[c & 15];
            } else {
                out += static_cast<char>(c);
            }
        }
    }
}

}

/**
 * @brief Hashes the compact JSON tuple in SolidCraft store::key field order.
 * @param text Original STEP source.
 * @param bodyIndex Optional zero-based body selection.
 * @param heal Healing policy.
 * @return Lowercase key for this format version and validation policy.
 */
std::string ImportStore::Key(std::string_view text, std::optional<std::size_t> bodyIndex, bool heal)
    const {
    /*
     * The first array spells SCSTEPI4 as decimal bytes, matching serde_json for a
     * Rust byte slice. A missing body selection is distinct from index zero.
     */
    std::string descriptor;
    descriptor.reserve(identity_.size() + 160);
    descriptor += "[[83,67,83,84,69,80,73,52],\"";
    AppendIdentity(descriptor, identity_);
    descriptor += "\",\"";
    descriptor += Digest(text);
    descriptor += "\",";
    if (bodyIndex) {
        char       digits[std::numeric_limits<std::size_t>::digits10 + 1];
        const auto end = std::to_chars(std::begin(digits), std::end(digits), *bodyIndex).ptr;
        descriptor.append(digits, end);
    } else {
        descriptor += "null";
    }
    descriptor += heal ? ",true," : ",false,";
    descriptor += Runtime::ThreadRigor() == Rigor::FAST ? "\"Fast\"]" : "\"Certified\"]";
    return Digest(descriptor);
}

}
