/**
 * @file compression.cc
 * @brief Encodes and decodes the LZW variant used by the memberlist wire protocol.
 */

#include "compression.h"

#include <array>
#include <algorithm>

namespace XOS::Memberlist::Detail {

namespace {

// Reserved codes and the upper bound of the 12-bit dictionary.
constexpr unsigned kClear     = 256;
constexpr unsigned kEnd       = 257;
constexpr unsigned kCodeLimit = 4096;
constexpr unsigned kTableSize = 2 * kCodeLimit;

}

/**
 * @brief Encodes bytes as a variable-width LZW stream.
 * @param data Input message.
 * @param limit Maximum acceptable compressed size.
 * @return Packed LSB-first codes, or an empty result if the size limit is exceeded.
 */
Bytes Compress(std::span<const std::uint8_t> data, std::size_t limit) {
    // Open addressing keeps at most half the slots occupied without allocating per phrase.
    std::array<std::uint32_t, kTableSize> dictionary{};
    Bytes                                 packed;
    packed.reserve(std::min(limit, data.size() / 2));
    unsigned      width       = 9;
    unsigned      next        = kEnd + 1;
    unsigned      pendingBits = 0;
    std::uint32_t accumulator = 0;

    // Flush bytes whenever the bit accumulator has a complete octet.
    const auto emit = [&](unsigned code) {
        accumulator |= static_cast<std::uint32_t>(code) << pendingBits;
        pendingBits += width;
        while (pendingBits >= 8) {
            packed.push_back(static_cast<std::uint8_t>(accumulator));
            accumulator >>= 8;
            pendingBits -= 8;
        }
    };

    // The decoder learns an entry after the next code; its width trails insertion by one.
    const auto advance = [&] {
        if (next == kCodeLimit - 1) {
            emit(kClear);
            dictionary.fill(0);
            width = 9;
            next  = kEnd + 1;
            return;
        }
        if (next == (1U << width)) {
            ++width;
        }
        ++next;
    };

    emit(kClear);
    if (!data.empty()) {
        unsigned prefix = data.front();
        for (const auto byte : data.subspan(1)) {
            const auto key  = static_cast<std::uint32_t>((prefix << 8) | byte);
            auto       slot = (key ^ (key >> 12)) & (kTableSize - 1);
            while (dictionary[slot] != 0 && dictionary[slot] >> 12 != key) {
                slot = (slot + 1) & (kTableSize - 1);
            }
            if (dictionary[slot] != 0) {
                prefix = dictionary[slot] & (kCodeLimit - 1);
                continue;
            }
            emit(prefix);
            if (packed.size() > limit) {
                return {};
            }
            if (next != kCodeLimit - 1) {
                dictionary[slot] = (key << 12) | next;
            }
            advance();
            prefix = byte;
        }
        emit(prefix);
        advance();
    }
    emit(kEnd);
    if (pendingBits != 0) {
        packed.push_back(static_cast<std::uint8_t>(accumulator));
    }
    if (packed.size() > limit) {
        return {};
    }
    return packed;
}

/**
 * @brief Expands a bounded LZW code stream into literal bytes.
 * @param data Stream of packed LSB-first codes.
 * @param limit Maximum permitted output size.
 * @return Bytes through the end code, or nullopt if validation fails.
 */
std::optional<Bytes> Decompress(std::span<const std::uint8_t> data, std::size_t limit) {
    // Entries can only refer to earlier entries, which bounds dictionary traversal.
    std::array<std::uint16_t, kCodeLimit> prefixes;
    std::array<std::uint8_t, kCodeLimit>  suffixes;
    std::array<std::uint8_t, kCodeLimit>  reverse;
    Bytes                                 output;
    unsigned                              next        = kEnd + 1;
    unsigned                              width       = 9;
    unsigned                              pendingBits = 0;
    std::uint32_t                         accumulator = 0;
    unsigned                              previous    = kCodeLimit;
    std::uint8_t                          head        = 0;

    while (true) {
        // Fill the accumulator only as far as the next code requires.
        while (pendingBits < width) {
            if (data.empty()) {
                return std::nullopt;
            }
            accumulator |= static_cast<std::uint32_t>(data.front()) << pendingBits;
            pendingBits += 8;
            data = data.subspan(1);
        }
        const auto code = accumulator & ((1U << width) - 1);
        accumulator >>= width;
        pendingBits -= width;
        if (code == kEnd) {
            return output;
        }
        if (code == kClear) {
            width    = 9;
            next     = kEnd + 1;
            previous = kCodeLimit;
            continue;
        }

        // A reference to the next slot repeats the prior expansion followed by its first byte.
        if (code > next || (code == next && previous == kCodeLimit)) {
            return std::nullopt;
        }
        std::size_t size    = 0;
        unsigned    current = code;
        if (code == next) {
            reverse[size++] = head;
            current         = previous;
        }
        while (current >= kEnd + 1) {
            reverse[size++] = suffixes[current];
            current         = prefixes[current];
        }
        head            = static_cast<std::uint8_t>(current);
        reverse[size++] = head;

        if (size > limit - output.size()) {
            return std::nullopt;
        }
        while (size > 0) {
            output.push_back(reverse[--size]);
        }
        if (previous != kCodeLimit && next < kCodeLimit) {
            prefixes[next] = static_cast<std::uint16_t>(previous);
            suffixes[next] = head;
            ++next;
            if (next == (1U << width) && width < 12) {
                ++width;
            }
        }
        previous = code;
    }
}

}
