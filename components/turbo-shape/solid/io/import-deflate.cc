/**
 * @file import-deflate.cc
 * @brief Encodes bounded STEP cache entries with a single recent match per hash.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#include "import-deflate.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Reverses a canonical prefix code for the low-bit-first DEFLATE stream.
 * @param value Right-aligned canonical prefix code.
 * @param count Number of meaningful bits, at most nine.
 * @return Reversed prefix code.
 */
constexpr unsigned Reverse(unsigned value, unsigned count) noexcept {
    value = ((value & 0x5555) << 1) | ((value & 0xaaaa) >> 1);
    value = ((value & 0x3333) << 2) | ((value & 0xcccc) >> 2);
    value = ((value & 0x0f0f) << 4) | ((value & 0xf0f0) >> 4);
    return ((value << 8 & 0xff00) | (value >> 8)) >> (16 - count);
}

/**
 * @brief Packs fixed codes and their extra bits in DEFLATE order.
 */
class FixedBlock {
public:

    /**
     * @brief Appends a low-bit-first field.
     * @param value Right-aligned unsigned field.
     * @param count Number of low bits to append.
     */
    void Put(unsigned value, unsigned count) {
        bits_ |= (value & ((1u << count) - 1)) << used_;
        used_ += count;
        while (used_ >= 8) {
            bytes_ += static_cast<char>(bits_);
            bits_ >>= 8;
            used_ -= 8;
        }
    }

    /**
     * @brief Encodes a literal, length symbol or end of block.
     * @param code RFC 1951 symbol in the range 0 through 285.
     */
    void Symbol(unsigned code) {
        if (code < 144) {
            Put(Reverse(48 + code, 8), 8);
        } else if (code < 256) {
            Put(Reverse(256 + code, 9), 9);
        } else if (code < 280) {
            Put(Reverse(code - 256, 7), 7);
        } else {
            Put(Reverse(code - 88, 8), 8);
        }
    }

    /**
     * @brief Encodes a previous run, including overlapping repetitions.
     * @param length Matched bytes in the range 3 through 258.
     * @param distance Offset into the preceding 32 KiB window.
     */
    void Match(unsigned length, unsigned distance) {
        /*
         * After the first eight lengths each group of four codes doubles the range.
         * Length 258 has its own code and no extra bits.
         */
        const auto n     = length - 3;
        const auto extra = n < 8 ? 0u : std::bit_width(n) - 3;
        if (length == 258) {
            Symbol(285);
        } else {
            Symbol(257 + 4 * extra + (n >> extra));
            Put(n, extra);
        }

        /*
         * Distance groups have two codes per extra bit. Only the prefix is reversed.
         */
        const auto d     = distance - 1;
        const auto shift = d < 4 ? 0u : std::bit_width(d) - 2;
        Put(Reverse(2 * shift + (d >> shift), 5), 5);
        Put(d, shift);
    }

    /**
     * @brief Aligned bytes emitted so far.
     */
    std::string bytes_;

private:

    /**
     * @brief Unemitted low bits and their count.
     */
    unsigned bits_ = 0;
    unsigned used_ = 0;
};

/**
 * @brief Stores incompressible data as a series of byte-aligned blocks.
 * @param input Complete raw payload.
 * @return Raw DEFLATE stream split on the 16-bit length limit.
 */
std::string Stored(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 5 * (1 + input.size() / 65535));
    do {
        /*
         * Each stored block carries a 16-bit length and its complement in little-endian order.
         */
        const auto length = static_cast<unsigned>(std::min<std::size_t>(65535, input.size()));
        out += static_cast<char>(length == input.size());
        for (const auto n : {length, ~length}) {
            out += static_cast<char>(n);
            out += static_cast<char>(n >> 8);
        }
        out.append(input.substr(0, length));
        input.remove_prefix(length);
    } while (!input.empty());
    return out;
}

}

/**
 * @brief Computes a fixed Huffman stream and stops if stored blocks are smaller.
 * @param bytes Complete bounded entry.
 * @return One raw DEFLATE stream.
 */
std::string DeflateImport(std::string_view bytes) {
    /*
     * The fixed block can be abandoned once it exceeds the stored representation.
     * A single final block starts with BFINAL set and BTYPE equal to one.
     */
    const auto limit = bytes.size() + 5 * (1 + bytes.size() / 65535);
    FixedBlock block;
    block.bytes_.reserve(std::min<std::size_t>(bytes.size(), 65536));
    block.Put(3, 3);

    /*
     * One-based offsets keep zero available as the empty sentinel. The hash table
     * scales with the input up to 64 KiB, with matches bounded to a 32 KiB window.
     */
    const auto bits = std::min(14u, static_cast<unsigned>(std::bit_width(bytes.size())));
    std::vector<std::uint32_t> recent(bytes.size() < 4 ? 0 : 1u << bits);
    for (std::size_t i = 0; i < bytes.size();) {
        if (block.bytes_.size() >= limit) {
            return Stored(bytes);
        }
        if (bytes.size() - i >= 4) {
            std::uint32_t value;
            std::memcpy(&value, bytes.data() + i, 4);
            const auto slot  = (value * 2654435761u) >> (32 - bits);
            const auto saved = std::exchange(recent[slot], static_cast<std::uint32_t>(i + 1));
            if (saved && i + 1 - saved <= 32768) {
                const auto previous = saved - 1;
                const auto end      = std::min<std::size_t>(258, bytes.size() - i);
                unsigned   length   = 0;
                while (length < end && bytes[previous + length] == bytes[i + length]) {
                    ++length;
                }
                if (length >= 3) {
                    block.Match(length, static_cast<unsigned>(i - previous));
                    i += length;
                    continue;
                }
            }
        }
        block.Symbol(static_cast<unsigned char>(bytes[i++]));
    }

    /*
     * The end symbol is followed by at most seven zero padding bits. Put emits only
     * complete bytes, so the unused bits stay in the temporary accumulator.
     */
    block.Symbol(256);
    block.Put(0, 7);
    if (block.bytes_.size() > limit) {
        return Stored(bytes);
    }
    return std::move(block.bytes_);
}

}
