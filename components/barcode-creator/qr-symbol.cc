/**
 * @file qr-symbol.cc
 * @brief Builds QR function patterns and scores all eight data masks using packed lines.
 */

#include "qr-support.h"

#if XOS_BARCODE_CREATOR_HAS_QR
#include "qr-symbol.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <limits>
#include <type_traits>

namespace XOS::BarcodeCreator::Detail {
namespace {

/**
 * @brief Temporary module bits. Fixed modules retain their color under every mask.
 */
constexpr std::uint8_t kDark  = 1;
constexpr std::uint8_t kFixed = 2;

/**
 * @brief Common period of the eight data masks along either coordinate.
 */
constexpr int kPeriod = 12;

/**
 * @brief Generates the eight mask bits for a single coordinate.
 * @param x Module column.
 * @param y Module row.
 * @return One bit per mask, set when that mask inverts this coordinate.
 */
constexpr unsigned MaskBits(int x, int y) noexcept {
    const int product = x * y;
    const int sum     = x + y;
    return ((sum % 2 == 0) << 0) | ((y % 2 == 0) << 1) | ((x % 3 == 0) << 2) |
           ((sum % 3 == 0) << 3) | (((x / 3 + y / 2) % 2 == 0) << 4) |
           ((product % 2 + product % 3 == 0) << 5) | (((product % 2 + product % 3) % 2 == 0) << 6) |
           (((sum % 2 + product % 3) % 2 == 0) << 7);
}

/**
 * @brief Mask tiles with all eight mask values packed into each cell.
 */
constexpr auto kMaskTile = [] {
    std::array<std::array<unsigned, kPeriod>, kPeriod> tile{};
    for (int y = 0; y < kPeriod; ++y) {
        for (int x = 0; x < kPeriod; ++x) {
            tile[y][x] = MaskBits(x, y);
        }
    }
    return tile;
}();

/**
 * @brief Horizontal and vertical mask lines through 192 cells, stored in native 64-bit words.
 */
constexpr auto kMaskLines = [] {
    using Chunks = std::array<std::uint64_t, 3>;
    std::array<std::array<std::array<Chunks, kPeriod>, 8>, 2> lines{};
    // Multiplication repeats a 12-bit tile without overlap. Rotate for each 64-bit boundary.
    constexpr std::uint64_t repeat     = 0x1001001001001001;
    constexpr auto          periodBits = (1u << kPeriod) - 1u;
    for (int axis = 0; axis < 2; ++axis) {
        for (int mask = 0; mask < 8; ++mask) {
            for (int index = 0; index < kPeriod; ++index) {
                unsigned unit = 0;
                for (int position = 0; position < kPeriod; ++position) {
                    const auto cell =
                        axis == 0 ? kMaskTile[index][position] : kMaskTile[position][index];
                    unit |= ((cell >> mask) & 1u) << position;
                }
                for (int chunk = 0; chunk < 3; ++chunk) {
                    const int  offset = 64 * chunk % kPeriod;
                    const auto rotated =
                        ((unit >> offset) | (unit << (kPeriod - offset))) & periodBits;
                    lines[axis][mask][index][chunk] = repeat * rotated;
                }
            }
        }
    }
    return lines;
}();

/**
 * @brief A packed line with a fixed number of 64-bit words and zero-filling cross-word shifts.
 * @tparam Words Number of words, determined by the largest coordinate on the line.
 */
template <std::size_t Words>
class PackedLine {
public:

    /**
     * @brief Initializes every bit to zero.
     */
    PackedLine() noexcept = default;

    /**
     * @brief Takes the active words of a precomputed mask.
     * @param chunks Mask words in ascending coordinate order.
     */
    explicit PackedLine(const std::array<std::uint64_t, 3>& chunks) noexcept {
        std::copy_n(chunks.data(), Words, words_.data());
    }

    /**
     * @brief Writes one module color.
     * @param position Module index within the line.
     * @param dark Value of the module.
     */
    void Set(int position, bool dark) noexcept {
        const auto bit  = std::uint64_t{1} << (position & 63);
        auto&      word = words_[position >> 6];
        word            = (word & ~bit) | (static_cast<std::uint64_t>(dark) << (position & 63));
    }

    /**
     * @brief Counts set module bits.
     * @return Number of dark modules.
     */
    int Count() const noexcept {
        int count = 0;
        for (auto word : words_) {
            count += std::popcount(word);
        }
        return count;
    }

    /**
     * @brief Compares all stored bits.
     * @param other Packed line with the same width.
     * @return True if the lines have the same colors.
     */
    bool operator==(const PackedLine& other) const noexcept = default;

    /**
     * @brief Intersects two lines.
     * @param other Packed line with the same width.
     * @return This line after retaining bits that occur in both lines.
     */
    PackedLine& operator&=(const PackedLine& other) noexcept {
        for (std::size_t i = 0; i < Words; ++i) {
            words_[i] &= other.words_[i];
        }
        return *this;
    }

    /**
     * @brief Unites two lines.
     * @param other Packed line with the same width.
     * @return This line after combining bits from both lines.
     */
    PackedLine& operator|=(const PackedLine& other) noexcept {
        for (std::size_t i = 0; i < Words; ++i) {
            words_[i] |= other.words_[i];
        }
        return *this;
    }

    /**
     * @brief Intersects packed module positions.
     * @param other Packed line with the same width.
     * @return A line containing bits set in both operands.
     */
    PackedLine operator&(const PackedLine& other) const noexcept {
        auto result = *this;
        return result &= other;
    }

    /**
     * @brief Combines packed module positions.
     * @param other Packed line with the same width.
     * @return A line containing bits set in either operand.
     */
    PackedLine operator|(const PackedLine& other) const noexcept {
        auto result = *this;
        return result |= other;
    }

    /**
     * @brief Toggles positions selected by another line.
     * @param other Packed line with the same width.
     * @return A line containing positions where the operands differ.
     */
    PackedLine operator^(const PackedLine& other) const noexcept {
        auto result = *this;
        for (std::size_t i = 0; i < Words; ++i) {
            result.words_[i] ^= other.words_[i];
        }
        return result;
    }

    /**
     * @brief Toggles every stored module.
     * @return The complement of the line, including padding.
     */
    PackedLine operator~() const noexcept {
        auto result = *this;
        for (auto& word : result.words_) {
            word = ~word;
        }
        return result;
    }

    /**
     * @brief Moves module bits toward smaller coordinates.
     * @param distance Nonnegative distance in modules.
     * @return Shifted line with zeros beyond the last module.
     */
    PackedLine operator>>(unsigned distance) const noexcept {
        PackedLine result;
        const auto whole = distance >> 6;
        const auto bits  = distance & 63;
        for (std::size_t i = 0; i + whole < Words; ++i) {
            const auto source = i + whole;
            result.words_[i]  = words_[source] >> bits;
            if (bits != 0 && source + 1 < Words) {
                result.words_[i] |= words_[source + 1] << (64 - bits);
            }
        }
        return result;
    }

    /**
     * @brief Moves module bits toward larger coordinates.
     * @param distance Nonnegative distance in modules.
     * @return Shifted line with zeros before the first module.
     */
    PackedLine operator<<(unsigned distance) const noexcept {
        PackedLine result;
        const auto whole = distance >> 6;
        const auto bits  = distance & 63;
        for (std::size_t i = whole; i < Words; ++i) {
            const auto source = i - whole;
            result.words_[i]  = words_[source] << bits;
            if (bits != 0 && source > 0) {
                result.words_[i] |= words_[source - 1] >> (64 - bits);
            }
        }
        return result;
    }

private:

    /**
     * @brief Native words, with the least significant bit at the start of each 64-module group.
     */
    std::array<std::uint64_t, Words> words_{};
};

/**
 * @brief Uses a native word for symbols through 61 modules and bit sets for larger symbols.
 */
template <std::size_t Width>
using Line = std::conditional_t<Width == 64, std::uint64_t, PackedLine<Width / 64>>;

/**
 * @brief Replaces one module in a packed line.
 * @param line Packed module colors.
 * @param position In-range position along the line.
 * @param dark Whether to set the bit or clear it.
 */
void SetLineBit(auto& line, int position, bool dark) noexcept {
    if constexpr (std::is_same_v<std::remove_reference_t<decltype(line)>, std::uint64_t>) {
        const auto bit = std::uint64_t{1} << position;
        line           = (line & ~bit) | (static_cast<std::uint64_t>(dark) << position);
    } else {
        line.Set(position, dark);
    }
}

/**
 * @brief Counts occupied modules in a packed line.
 * @param line Packed module colors.
 * @return Number of one bits.
 */
int CountLine(const auto& line) noexcept {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(line)>, std::uint64_t>) {
        return std::popcount(line);
    } else {
        return line.Count();
    }
}

/**
 * @brief Shifts a packed line toward the start, with zeros outside the stored range.
 * @param line Packed module colors.
 * @param distance Nonnegative shift distance in modules.
 * @return Shifted line.
 */
auto ShiftRight(const auto& line, int distance) noexcept {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(line)>, std::uint64_t>) {
        return distance < 64 ? line >> distance : std::uint64_t{0};
    } else {
        return line >> distance;
    }
}

/**
 * @brief Shifts a packed line toward the end, with zeros outside the stored range.
 * @param line Packed module colors.
 * @param distance Nonnegative shift distance in modules.
 * @return Shifted line.
 */
auto ShiftLeft(const auto& line, int distance) noexcept {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(line)>, std::uint64_t>) {
        return distance < 64 ? line << distance : std::uint64_t{0};
    } else {
        return line << distance;
    }
}

/**
 * @brief Takes the required prefix of a packed periodic line.
 * @tparam Width Storage width in bits, selecting one, two or three native words.
 * @param words The source chunks in increasing coordinate order.
 * @return Packed inversion bits.
 */
template <std::size_t Width>
Line<Width> LoadLine(const std::array<std::uint64_t, 3>& words) noexcept {
    if constexpr (Width == 64) {
        return words[0];
    } else {
        return Line<Width>(words);
    }
}

/**
 * @brief Appends the binary polynomial remainder to a metadata message.
 * @param message Original message.
 * @param generator BCH generator including its leading term.
 * @param dataBits Number of message bits.
 * @param parityBits Number of parity bits.
 * @return Systematic protected word.
 */
constexpr unsigned Protect(unsigned message, unsigned generator, int dataBits, int parityBits) {
    const unsigned code      = message << parityBits;
    unsigned       remainder = code;
    for (int offset = dataBits - 1; offset >= 0; --offset) {
        if ((remainder & (1u << (offset + parityBits))) != 0) {
            remainder ^= generator << offset;
        }
    }
    return code | remainder;
}

/**
 * @brief Maps L, M, Q, H and all eight mask indices to their protected format words.
 */
constexpr auto kFormat = [] {
    constexpr std::array<unsigned, 4>      flags{1, 0, 3, 2};
    std::array<std::array<unsigned, 8>, 4> words{};
    for (int level = 0; level < 4; ++level) {
        for (unsigned mask = 0; mask < 8; ++mask) {
            words[level][mask] = Protect((flags[level] << 3) | mask, 0x537, 5, 10) ^ 0x5412;
        }
    }
    return words;
}();

/**
 * @brief Writes both copies of the format word without overwriting the timing patterns.
 * @param side Grid side in modules.
 * @param word Protected, masked format word.
 * @param put Callable that writes a module at a column and row.
 */
void WriteFormat(int side, unsigned word, const auto& put) noexcept {
    for (int bit = 0; bit < 15; ++bit) {
        const bool dark = (word & (1u << bit)) != 0;
        if (bit < 8) {
            put(8, bit < 6 ? bit : bit + 1, dark);
            put(side - 1 - bit, 8, dark);
        } else {
            put(bit == 8 ? 7 : 14 - bit, 8, dark);
            put(8, side - 15 + bit, dark);
        }
    }
}

/**
 * @brief Fills the finder, timing, alignment, format and version areas.
 * @param words Version and error correction level.
 * @param symbol Empty grid that receives reserved module flags and colors.
 */
void DrawFunctions(const QrCodewords& words, QrSymbol& symbol) noexcept {
    const int  side = symbol.side_;
    const auto put  = [&](int x, int y, bool dark) {
        symbol.modules_[y * side + x] = static_cast<std::uint8_t>(kFixed | dark);
    };
    // Draw uninterrupted timing lines first; overlapping finder and alignment cells replace them.
    for (int i = 0; i < side; ++i) {
        put(i, 6, (i & 1) == 0);
        put(6, i, (i & 1) == 0);
    }
    const auto finder = [&](int x, int y) {
        // Clip the white separator at the symbol edge.
        for (int dy = std::max(-4, -y); dy <= std::min(4, side - 1 - y); ++dy) {
            for (int dx = std::max(-4, -x); dx <= std::min(4, side - 1 - x); ++dx) {
                const int radius = std::max(std::abs(dx), std::abs(dy));
                put(x + dx, y + dy, radius < 2 || radius == 3);
            }
        }
    };
    finder(3, 3);
    finder(side - 4, 3);
    finder(3, side - 4);

    // Align at every intersection except the three already occupied by finder patterns.
    std::array<int, 7> positions;
    const int          count = Barcode::Detail::AlignmentCoordinates(words.version_, positions);
    for (int y = 0; y < count; ++y) {
        for (int x = 0; x < count; ++x) {
            if ((y == 0 && (x == 0 || x == count - 1)) || (x == 0 && y == count - 1)) {
                continue;
            }
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    const int radius = std::max(std::abs(dx), std::abs(dy));
                    put(positions[x] + dx, positions[y] + dy, radius != 1);
                }
            }
        }
    }
    WriteFormat(side, 0, put);
    put(8, side - 8, true);
    if (words.version_ >= 7) {
        const auto word = Protect(words.version_, 0x1f25, 6, 12);
        for (int bit = 0; bit < 18; ++bit) {
            const int  x    = side - 11 + bit % 3;
            const int  y    = bit / 3;
            const bool dark = (word & (1u << bit)) != 0;
            put(x, y, dark);
            put(y, x, dark);
        }
    }
}

/**
 * @brief Writes codeword bits and zero remainder bits in two-column stripes.
 * @param words Interleaved codewords in transmission order.
 * @param symbol Grid whose function modules have already been reserved.
 */
void PlaceWords(const QrCodewords& words, QrSymbol& symbol) noexcept {
    const int side = symbol.side_;
    const int size = words.size_ * 8;
    int       bit  = 0;
    int       step = -1;
    for (int right = side - 1; right > 0; right -= 2) {
        if (right == 6) {
            // The dedicated timing column never changes the direction of traversal.
            --right;
        }
        const int first = step < 0 ? side - 1 : 0;
        const int stop  = step < 0 ? -1 : side;
        for (int y = first; y != stop; y += step) {
            for (int x = right; x >= right - 1; --x) {
                auto& module = symbol.modules_[y * side + x];
                if ((module & kFixed) == 0 && bit < size) {
                    module = (words.bytes_[bit / 8] >> (7 - bit % 8)) & kDark;
                    ++bit;
                }
            }
        }
        step = -step;
    }
}

/**
 * @brief Unmasked colors and writable modules for one row or column.
 */
template <std::size_t Width>
struct MaskLine {
    /**
     * @brief Dark module positions and positions at which the current mask can invert them.
     */
    Line<Width> dark_;
    Line<Width> data_;
};

/**
 * @brief Counts finder-like dark and light runs with adjacent white space.
 * @param line Dark modules with zero padding outside the symbol.
 * @return Number of 1:1:3:1:1 patterns with a light margin at least four times their unit.
 */
int CountFinderRuns(const auto& line) noexcept {
    // Score the one-module pattern with fixed shifts. Each set bit represents a possible start.
    const auto pair       = line & (line >> 1);
    const auto triple     = pair & (line >> 2);
    const auto starts     = line & (triple >> 2) & (line >> 6);
    const auto blocked    = (line << 1) | (line >> 1) | (line >> 5) | (line >> 7);
    auto       busyAfter  = line | (line >> 1);
    auto       busyBefore = line | (line << 1);
    const auto before     = (busyBefore | (busyBefore << 2)) << 1;
    const auto after      = (busyAfter | (busyAfter >> 2)) >> 7;
    int        count      = CountLine(starts & ~(blocked | (before & after)));

    // A center with at least six dark modules is required before a wider match is possible.
    if ((triple & (triple >> 3)) == decltype(triple){}) {
        return count;
    }
    auto dark = pair;
    for (int unit = 2;; ++unit) {
        const auto center = dark & ShiftRight(dark, unit) & ShiftRight(dark, 2 * unit);
        if (center == decltype(center){}) {
            break;
        }
        // The two one-unit spaces bound the center and the outside dark runs.
        const auto candidates = dark & ShiftRight(dark, 6 * unit) & ShiftRight(center, 2 * unit) &
                                ~(ShiftRight(busyAfter, unit) | ShiftRight(busyAfter, 5 * unit) |
                                  (line << 1) | ShiftRight(line, 7 * unit));
        if (candidates != decltype(candidates){}) {
            const auto preceding = busyBefore | ShiftLeft(busyBefore, unit);
            const auto following = busyAfter | ShiftRight(busyAfter, unit);
            count += CountLine(
                candidates & (~((preceding | ShiftLeft(preceding, 2 * unit)) << 1) |
                              ~ShiftRight(following | ShiftRight(following, 2 * unit), 7 * unit)));
        }
        dark &= ShiftRight(line, unit);
        busyAfter |= ShiftRight(line, unit);
        busyBefore |= ShiftLeft(line, unit);
    }
    return count;
}

/**
 * @brief Scores long monochrome runs and finder-like patterns along one line.
 * @param line Dark modules.
 * @param validStarts Positions that can begin a five-module run.
 * @return Sum of the two line penalties.
 */
int LinePenalty(const auto& line, const auto& validStarts) noexcept {
    // Each five-module window contributes one point, with two more at the beginning of its run.
    const auto equal = ~(line ^ (line >> 1));
    const auto pairs = equal & (equal >> 1);
    const auto runs  = pairs & (pairs >> 2) & validStarts;
    return CountLine(runs) + 2 * CountLine(runs & ~(runs << 1)) + 40 * CountFinderRuns(line);
}

/**
 * @brief Selects a mask by scoring packed rows and columns, including each candidate's format word.
 * @tparam Width Packed line width, at least the symbol side.
 * @param symbol Unmasked colors and reserved module flags.
 * @param level Error correction level indexed L, M, Q, H.
 * @return Lowest-penalty mask index, with ties resolved by index.
 */
template <std::size_t Width>
int SelectMask(const QrSymbol& symbol, int level) noexcept {
    const int      side  = symbol.side_;
    constexpr auto limit = std::min<std::size_t>(Width, Barcode::Detail::kMaxQrSide);
    std::array<MaskLine<Width>, limit> rows{};
    std::array<MaskLine<Width>, limit> columns{};
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const auto module = symbol.modules_[y * side + x];
            if ((module & kDark) != 0) {
                SetLineBit(rows[y].dark_, x, true);
                SetLineBit(columns[x].dark_, y, true);
            }
            if ((module & kFixed) == 0) {
                SetLineBit(rows[y].data_, x, true);
                SetLineBit(columns[x].data_, y, true);
            }
        }
    }
    const auto all          = ~Line<Width>{};
    const auto validRuns    = all >> (Width - side + 4);
    const auto validSquares = all >> (Width - side + 1);
    int        best         = std::numeric_limits<int>::max();
    int        selected     = 0;
    for (int mask = 0; mask < 8; ++mask) {
        WriteFormat(side, kFormat[level][mask], [&](int x, int y, bool dark) {
            SetLineBit(rows[y].dark_, x, dark);
            SetLineBit(columns[x].dark_, y, dark);
        });
        int         penalty = 0;
        int         dark    = 0;
        Line<Width> previous{};
        for (int i = 0; i < side && penalty < best; ++i) {
            const auto row =
                rows[i].dark_ ^ (rows[i].data_ & LoadLine<Width>(kMaskLines[0][mask][i % kPeriod]));
            const auto col = columns[i].dark_ ^
                             (columns[i].data_ & LoadLine<Width>(kMaskLines[1][mask][i % kPeriod]));
            penalty += LinePenalty(row, validRuns) + LinePenalty(col, validRuns);
            dark += CountLine(row);
            if (i > 0) {
                // Count each monochrome 2-by-2 square once, when its lower row is scored.
                const auto black = row & previous;
                const auto white = ~(row | previous);
                penalty +=
                    3 * CountLine(((black & (black >> 1)) | (white & (white >> 1))) & validSquares);
            }
            previous = row;
        }
        // Each crossed 5% step from an even dark/light split contributes ten points.
        const int area      = side * side;
        const int deviation = std::abs(20 * dark - 10 * area);
        penalty += 10 * ((deviation - 1) / area);
        if (penalty < best) {
            best     = penalty;
            selected = mask;
        }
    }
    return selected;
}

}  // namespace

/**
 * @brief Builds a masked QR grid and converts its module flags to grayscale samples.
 * @param words Interleaved stream and metadata.
 * @param symbol Destination grid.
 */
void BuildQrSymbol(const QrCodewords& words, QrSymbol& symbol) noexcept {
    const int side = 17 + 4 * words.version_;
    symbol.side_   = side;
    std::fill_n(symbol.modules_.data(), side * side, std::uint8_t{0});
    DrawFunctions(words, symbol);
    PlaceWords(words, symbol);

    // Dispatch by line width to keep the common short-URL path within a single machine word.
    const int mask = side <= 64    ? SelectMask<64>(symbol, words.level_)
                     : side <= 128 ? SelectMask<128>(symbol, words.level_)
                                   : SelectMask<192>(symbol, words.level_);
    WriteFormat(side, kFormat[words.level_][mask], [&](int x, int y, bool dark) {
        symbol.modules_[y * side + x] = static_cast<std::uint8_t>(kFixed | dark);
    });
    // Consume the same prepacked inversion masks used by the scorer, one native word at a time.
    for (int y = 0; y < side; ++y) {
        auto*       row   = symbol.modules_.data() + y * side;
        const auto& masks = kMaskLines[0][mask][y % kPeriod];
        for (int x = 0; x < side; x += 64) {
            const auto bits   = masks[x / 64];
            const int  length = std::min(64, side - x);
            for (int i = 0; i < length; ++i) {
                const auto module = row[x + i];
                const bool invert = (module & kFixed) == 0 && ((bits >> i) & 1) != 0;
                row[x + i]        = ((module & kDark) != 0) != invert ? 0 : 255;
            }
        }
    }
}

}  // namespace XOS::BarcodeCreator::Detail

#endif  // XOS_BARCODE_CREATOR_HAS_QR
