/**
 * @file inflate.cc
 * @brief Stored, fixed-code and dynamic-code DEFLATE blocks with checked back references.
 */

#include "inflate.h"

#include "codec.h"

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Reads least-significant-bit-first fields from a bounded compressed stream.
 */
struct Bits {
    /**
     * @brief Borrowed source and next unread bit.
     */
    Text   bytes_;
    size_t offset_ = 0;

    /**
     * @brief Consumes a field up to sixteen bits.
     * @param width Field size.
     * @return Unsigned field value.
     */
    unsigned Get(unsigned width) {
        Check(offset_ + width <= bytes_.size() * 8, "Truncated compressed data");
        unsigned value = 0;
        for (unsigned i = 0; i < width; ++i, ++offset_) {
            value |= ((uint8_t(bytes_[offset_ / 8]) >> (offset_ % 8)) & 1u) << i;
        }
        return value;
    }
};

/**
 * @brief Stores symbol ranges of each length in canonical prefix order.
 */
class Codes final {
public:

    /**
     * @brief Builds a compact decode table without materializing a binary tree.
     * @param lengths Number of bits for each symbol, zero if absent.
     */
    explicit Codes(std::span<const unsigned> lengths) {
        for (auto n : lengths) {
            if (n) {
                ++counts_.at(n);
            }
        }
        unsigned code = 0;
        for (unsigned n = 1; n < counts_.size(); ++n) {
            code = (code << 1) + counts_[n];
            Check(code <= (1u << n), "Oversubscribed prefix code");
            for (unsigned i = 0; i < lengths.size(); ++i) {
                if (lengths[i] == n) {
                    symbols_.push_back(i);
                }
            }
        }
    }

    /**
     * @brief Decodes one canonical symbol.
     * @param bits Remaining compressed input.
     * @return Symbol index in the original code length sequence.
     * @throws std::invalid_argument When no assigned prefix matches.
     */
    unsigned Symbol(Bits& bits) const {
        unsigned value = 0, base = 0;
        for (unsigned n = 1; n < counts_.size(); ++n) {
            value = value * 2 + bits.Get(1);
            if (value < counts_[n]) {
                return symbols_[base + value];
            }
            base += counts_[n];
            value -= counts_[n];
        }
        throw std::invalid_argument("Unassigned prefix code");
    }

private:

    /**
     * @brief Histogram by bit length and symbols sorted by length then value.
     */
    std::array<unsigned, 16> counts_{};
    std::vector<unsigned>    symbols_;
};

/**
 * @brief Expands run-length encoded literal and distance code lengths.
 * @param bits Current block.
 * @param literalCount Output size of the first alphabet.
 * @return Concatenated canonical lengths.
 */
std::vector<unsigned> Dynamic(Bits& bits, unsigned& literalCount) {
    constexpr unsigned kOrder[] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    literalCount     = 257 + bits.Get(5);
    const auto total = literalCount + 1 + bits.Get(5);
    const auto count = 4 + bits.Get(4);
    Check(literalCount <= 286);
    std::array<unsigned, 19> alphabet{};
    for (size_t i = 0; i < count; ++i) {
        alphabet[kOrder[i]] = bits.Get(3);
    }
    const Codes           codes(alphabet);
    std::vector<unsigned> lengths;
    while (lengths.size() < total) {
        const auto c = codes.Symbol(bits);
        if (c < 16) {
            lengths.push_back(c);
        } else {
            Check(c != 16 || !lengths.empty());
            const auto     n     = c == 18 ? 11 + bits.Get(7) : 3 + bits.Get(c == 16 ? 2 : 3);
            const unsigned value = c == 16 ? lengths.back() : 0;
            Check(lengths.size() + n <= total);
            lengths.insert(lengths.end(), n, value);
        }
    }
    Check(lengths[256] > 0);
    return lengths;
}

}

/**
 * @brief Decodes complete blocks while enforcing size and window constraints before each copy.
 * @param bytes Compressed payload.
 * @param limit Uncompressed byte budget.
 * @return Exact expanded data.
 * @throws std::invalid_argument On malformed data, trailing bytes or a limit violation.
 */
std::string InflateBounded(std::string_view bytes, size_t limit) {
    constexpr unsigned kLength[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    Bits               bits{bytes};
    std::string        output;
    output.reserve(std::min(limit, bytes.size() * 4));
    bool last = false;
    while (!last) {
        last            = bits.Get(1);
        const auto type = bits.Get(2);
        if (!type) {
            bits.offset_   = (bits.offset_ + 7) & ~size_t(7);
            const size_t n = bits.Get(16);
            Check(
                (n ^ bits.Get(16)) == 65535 && n <= limit - output.size() &&
                bits.offset_ / 8 + n <= bytes.size());
            output += bytes.substr(bits.offset_ / 8, n);
            bits.offset_ += n * 8;
            continue;
        }
        Check(type != 3);
        unsigned              split = 288;
        std::vector<unsigned> lengths;
        if (type == 1) {
            lengths.resize(144, 8);
            lengths.resize(256, 9);
            lengths.resize(280, 7);
            lengths.resize(288, 8);
            lengths.resize(320, 5);
        } else {
            lengths = Dynamic(bits, split);
        }
        const Codes literals({lengths.data(), split}),
            distances({lengths.data() + split, lengths.size() - split});
        while (true) {
            const auto symbol = literals.Symbol(bits);
            if (symbol == 256) {
                break;
            }
            if (symbol < 256) {
                Check(output.size() < limit);
                output += char(symbol);
                continue;
            }
            Check(symbol <= 285);
            const auto k      = symbol - 257;
            const auto length = kLength[k] + bits.Get(k < 8 || k == 28 ? 0 : k / 4 - 1);
            const auto id     = distances.Symbol(bits);
            Check(id < 30);
            const auto   extra = id < 4 ? 0 : id / 2 - 1;
            const size_t distance =
                id < 4 ? id + 1 : 1 + ((2 + (id & 1)) << extra) + bits.Get(extra);
            Check(
                distance <= output.size() && length <= limit - output.size(),
                "Invalid compressed back reference");
            for (unsigned j = 0; j < length; ++j) {
                output += output[output.size() - distance];
            }
        }
    }
    Check((bits.offset_ + 7) / 8 == bytes.size(), "Wrong inflated byte count");
    return output;
}

/**
 * @brief Requires an exact size when the enclosing package declares one.
 * @param bytes Raw compressed payload.
 * @param size Expected number of decoded bytes.
 * @return Complete expanded member.
 * @throws std::invalid_argument On a decoding error or inconsistent declared length.
 */
std::string Inflate(std::string_view bytes, size_t size) {
    auto output = InflateBounded(bytes, size);
    Check(output.size() == size, "Wrong inflated byte count");
    return output;
}

}
