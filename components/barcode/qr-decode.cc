/**
 * @file qr-decode.cc
 * @brief Reads QR metadata, extracts interleaved codewords, and corrects the symbol.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "qr-decode.h"

#include "qr-layout.h"
#include "qr-payload.h"
#include "reed-solomon.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Generates a BCH word by appending the remainder of polynomial division.
 * @param value Message bits.
 * @param generator Generator polynomial with its leading term.
 * @param parity Number of check bits.
 * @return The unmasked protected message.
 */
constexpr unsigned Protect(unsigned value, unsigned generator, int parity) noexcept {
    const unsigned shifted   = value << parity;
    unsigned       remainder = shifted;
    for (int bit = static_cast<int>(std::bit_width(remainder)) - 1; bit >= parity; --bit) {
        if (remainder & (1u << bit)) {
            remainder ^= generator << (bit - parity);
        }
    }
    return shifted | remainder;
}

/**
 * @brief Protected format words for the 32 combinations of correction level and mask.
 */
constexpr auto kFormatWords = [] {
    std::array<unsigned, 32> words{};
    for (unsigned value = 0; value < words.size(); ++value) {
        words[value] = Protect(value, 0x537, 10) ^ 0x5412;
    }
    return words;
}();

/**
 * @brief Locates the format message within three errors of either recorded copy.
 * @tparam Read Callable for a module at a column and row.
 * @param read Module accessor.
 * @param side Number of modules per side.
 * @return Format bits, or -1 if no BCH match is close enough.
 */
template <typename Read>
int ReadFormat(const Read& read, int side) noexcept {
    unsigned first  = 0;
    unsigned second = 0;
    for (int x = 0; x < 6; ++x) {
        first = (first << 1) | read(x, 8);
    }
    for (int x = 7; x <= 8; ++x) {
        first = (first << 1) | read(x, 8);
    }
    first = (first << 1) | read(8, 7);
    for (int y = 5; y >= 0; --y) {
        first = (first << 1) | read(8, y);
    }
    for (int y = side - 1; y >= side - 7; --y) {
        second = (second << 1) | read(8, y);
    }
    for (int x = side - 8; x < side; ++x) {
        second = (second << 1) | read(x, 8);
    }
    int best     = -1;
    int distance = 4;
    for (int value = 0; value < static_cast<int>(kFormatWords.size()); ++value) {
        const int errors = std::min(
            std::popcount(kFormatWords[value] ^ first),
            std::popcount(kFormatWords[value] ^ second));
        if (errors < distance) {
            distance = errors;
            best     = value;
        }
    }
    return best;
}

/**
 * @brief Verifies the explicit version when the symbol has version information.
 * @tparam Read Callable for a module at a column and row.
 * @param read Module accessor.
 * @param side Number of modules per side.
 * @param version Version inferred from the grid dimensions.
 * @return True for an implicit version or a correctable matching version field.
 */
template <typename Read>
bool CheckVersion(const Read& read, int side, int version) noexcept {
    if (version < 7) {
        return true;
    }
    unsigned first  = 0;
    unsigned second = 0;
    for (int i = 5; i >= 0; --i) {
        for (int j = side - 9; j >= side - 11; --j) {
            first  = (first << 1) | read(j, i);
            second = (second << 1) | read(i, j);
        }
    }
    const unsigned expected = Protect(version, 0x1f25, 12);
    return std::popcount(first ^ expected) <= 3 || std::popcount(second ^ expected) <= 3;
}

/**
 * @brief Marks structural modules that must be skipped during data traversal.
 * @param reserved Mutable row-major flags initialized to zero.
 * @param side Grid side in modules.
 * @param version Symbol version.
 */
void ReservePatterns(std::span<std::uint32_t> reserved, int side, int version) noexcept {
    // A rectangle is small and each segment of a row is contiguous.
    const auto mark = [&](int left, int top, int width, int height) {
        for (int row = top; row < top + height; ++row) {
            for (int column = left; column < left + width; ++column) {
                const int bit = row * side + column;
                reserved[bit >> 5] |= std::uint32_t{1} << (bit & 31);
            }
        }
    };
    mark(0, 0, 9, 9);
    mark(side - 8, 0, 8, 9);
    mark(0, side - 8, 9, 8);
    mark(6, 9, 1, side - 17);
    mark(9, 6, side - 17, 1);
    std::array<int, 7> positions{};
    const int          count = AlignmentCoordinates(version, positions);
    for (int y = 0; y < count; ++y) {
        for (int x = 0; x < count; ++x) {
            if ((x == 0 && (y == 0 || y == count - 1)) || (x == count - 1 && y == 0)) {
                continue;
            }
            mark(positions[x] - 2, positions[y] - 2, 5, 5);
        }
    }
    if (version >= 7) {
        mark(side - 11, 0, 3, 6);
        mark(0, side - 11, 6, 3);
    }
}

/**
 * @brief Tests one of the eight QR data mask patterns.
 * @tparam Mask Selected format mask index.
 * @param x Module column.
 * @param y Module row.
 * @return Whether the data module was inverted by the mask.
 */
template <int Mask>
bool IsMasked(int x, int y) noexcept {
    if constexpr (Mask == 0) {
        return (x + y) % 2 == 0;
    }
    if constexpr (Mask == 1) {
        return y % 2 == 0;
    }
    if constexpr (Mask == 2) {
        return x % 3 == 0;
    }
    if constexpr (Mask == 3) {
        return (x + y) % 3 == 0;
    }
    if constexpr (Mask == 4) {
        return (x / 3 + y / 2) % 2 == 0;
    }
    if constexpr (Mask == 5) {
        return x * y % 2 + x * y % 3 == 0;
    }
    if constexpr (Mask == 6) {
        return (x * y % 2 + x * y % 3) % 2 == 0;
    }
    return ((x + y) % 2 + x * y % 3) % 2 == 0;
}

/**
 * @brief Unmasks data modules and follows the QR two-column zigzag.
 * @tparam Mask QR mask index.
 * @tparam Read Callable for a module at a column and row.
 * @param read Module accessor.
 * @param reserved Structural module flags.
 * @param side Number of rows and columns.
 * @param bytes Copy of the full codeword stream, excluding remainder bits.
 * @return Full codeword count.
 */
template <int Mask, typename Read>
int Extract(
    const Read&                    read,
    std::span<const std::uint32_t> reserved,
    int                            side,
    std::span<std::uint8_t>        bytes) noexcept {
    bool     upwards = true;
    int      count   = 0;
    int      bits    = 0;
    unsigned word    = 0;
    for (int right = side - 1; right > 0; right -= 2) {
        if (right == 6) {
            --right;
        }
        for (int step = 0; step < side; ++step) {
            const int y = upwards ? side - 1 - step : step;
            for (int x = right; x >= right - 1; --x) {
                const int bit = y * side + x;
                if (!(reserved[bit >> 5] & (std::uint32_t{1} << (bit & 31)))) {
                    word = (word << 1) | (read(x, y) ^ IsMasked<Mask>(x, y));
                    if (++bits == 8) {
                        if (count == static_cast<int>(bytes.size())) {
                            return -1;
                        }
                        bytes[count++] = static_cast<std::uint8_t>(word);
                        bits           = 0;
                    }
                }
            }
        }
        upwards = !upwards;
    }
    return count;
}

/**
 * @brief Reassembles unequal QR blocks, verifies each block and joins its data words.
 * @param words Interleaved words extracted from the symbol.
 * @param version QR version.
 * @param format Decoded format message.
 * @return Parsed payload, or std::nullopt for an uncorrectable block.
 */
std::optional<std::string>
JoinBlocks(std::span<const std::uint8_t> words, int version, int format) {
    constexpr int kLevels[]  = {1, 0, 3, 2};
    const int     level      = kLevels[format >> 3];
    const int     blocks     = kQrBlockCounts[version - 1][level];
    const int     parity     = kQrParityCounts[version - 1][level];
    const int     count      = static_cast<int>(words.size());
    const int     shortSize  = count / blocks;
    const int     longCount  = count % blocks;
    const int     shortCount = blocks - longCount;
    const int     shortData  = shortSize - parity;
    if (shortData < 1 || shortSize >= 255) {
        return std::nullopt;
    }

    // Data words are interleaved first, then all parity words at the same offsets.
    std::array<std::uint8_t, kMaxQrCodewords> payload;
    int                                       written = 0;
    for (int i = 0; i < blocks; ++i) {
        const int                     extra    = i >= shortCount ? 1 : 0;
        const int                     dataSize = shortData + extra;
        std::array<std::uint8_t, 255> block;
        for (int j = 0; j < shortData; ++j) {
            block[j] = words[j * blocks + i];
        }
        const int parityStart = shortData * blocks + longCount;
        if (extra != 0) {
            block[shortData] = words[shortData * blocks + i - shortCount];
        }
        for (int j = 0; j < parity; ++j) {
            block[dataSize + j] = words[parityStart + j * blocks + i];
        }
        if (!CorrectQrBlock(std::span(block).first(dataSize + parity), parity)) {
            return std::nullopt;
        }
        std::copy_n(block.data(), dataSize, payload.data() + written);
        written += dataSize;
    }
    return ReadQrPayload(std::span(payload).first(written), version);
}

/**
 * @brief Decodes a symbol in one of its two reflection orientations.
 * @tparam Mirrored Whether the module coordinates need transposition.
 * @param modules Square sampled grid.
 * @param side Grid dimension in modules.
 * @return Payload when both metadata and data validate.
 */
template <bool Mirrored>
std::optional<std::string> DecodeOrientation(std::span<const std::uint8_t> modules, int side) {
    const auto read = [&](int x, int y) { return modules[Mirrored ? x * side + y : y * side + x]; };
    const int  format  = ReadFormat(read, side);
    const int  version = (side - 17) / 4;
    if (format < 0 || !CheckVersion(read, side, version)) {
        return std::nullopt;
    }

    // Only allocate structural flags after a plausible format is found.
    std::array<std::uint32_t, (kMaxQrSide * kMaxQrSide + 31) / 32> flags;
    auto reserved = std::span(flags).first((side * side + 31) / 32);
    std::fill(reserved.begin(), reserved.end(), 0);
    ReservePatterns(reserved, side, version);
    std::array<std::uint8_t, kMaxQrCodewords> bytes;
    using Reader           = decltype(read);
    constexpr auto extract = std::array{
        Extract<0, Reader>,
        Extract<1, Reader>,
        Extract<2, Reader>,
        Extract<3, Reader>,
        Extract<4, Reader>,
        Extract<5, Reader>,
        Extract<6, Reader>,
        Extract<7, Reader>,
    };
    const int count = extract[format & 7](read, reserved, side, bytes);
    if (count < 0) {
        return std::nullopt;
    }
    return JoinBlocks(std::span(bytes).first(count), version, format);
}

}  // namespace

/**
 * @brief Checks both coordinate orientations of a sampled QR symbol.
 * @param modules Grid bits in row order.
 * @param side Side measured in modules.
 * @return A validated payload or std::nullopt.
 */
std::optional<std::string> DecodeQrGrid(std::span<const std::uint8_t> modules, int side) {
    if (side < 21 || side > kMaxQrSide || side % 4 != 1 ||
        modules.size() != static_cast<std::size_t>(side * side)) {
        return std::nullopt;
    }
    if (auto result = DecodeOrientation<false>(modules, side)) {
        return result;
    }
    return DecodeOrientation<true>(modules, side);
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
