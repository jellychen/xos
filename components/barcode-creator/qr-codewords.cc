/**
 * @file qr-codewords.cc
 * @brief Encodes payload bits and generates Reed–Solomon parity over GF(256).
 */

#include "qr-support.h"

#if XOS_BARCODE_CREATOR_HAS_QR
#include "qr-codewords.h"

#include <algorithm>
#include <cstddef>
#include <span>

namespace XOS::BarcodeCreator::Detail {
namespace {

using Barcode::Detail::kQrBlockCounts;
using Barcode::Detail::kQrParityCounts;

/**
 * @brief Maximum digit count and maximum number of parity codewords in a block.
 */
constexpr int kMaxDigits = 7089;
constexpr int kMaxParity = 30;

/**
 * @brief Reserved logarithm index for zero, beyond the range of any two nonzero logarithms.
 */
constexpr std::uint16_t kZeroLog = 512;

/**
 * @brief QR mode indicator values and local byte classifications.
 */
enum class Mode : unsigned {
    /** @brief Invalid UTF-8. */
    INVALID = 0,
    /** @brief Groups of up to three decimal digits. */
    NUMERIC = 1,
    /** @brief Pairs from the 45-character QR alphabet. */
    ALPHANUMERIC = 2,
    /** @brief Byte mode for ASCII. */
    BYTE = 4,
    /** @brief Byte mode preceded by UTF-8 ECI assignment 26. */
    UTF8 = 7,
};

/**
 * @brief Table of alphanumeric values, with 255 marking bytes outside the repertoire.
 */
constexpr auto kAlphabet = [] {
    constexpr std::string_view    characters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    std::array<std::uint8_t, 256> values;
    values.fill(255);
    for (std::size_t i = 0; i < characters.size(); ++i) {
        values[static_cast<unsigned char>(characters[i])] = static_cast<std::uint8_t>(i);
    }
    return values;
}();

/**
 * @brief Counts total codewords by subtracting function patterns from the grid.
 * @param version Model 2 version, 1 through 40.
 * @return Number of complete data and parity codewords.
 */
constexpr int WordCount(int version) noexcept {
    const int side = 17 + 4 * version;
    // Finder, separator, format and timing cells occupy three corners and two timing lines.
    int modules = side * side - 225 - 2 * (side - 17);
    if (version > 1) {
        // Three alignment patterns are omitted and each interior timing crossover shares five
        // cells.
        const int count = version / 7 + 2;
        modules -= 25 * (count * count - 3) - 10 * (count - 2);
    }
    if (version >= 7) {
        modules -= 36;
    }
    return modules / 8;
}

/**
 * @brief Counts codewords available for payload and padding.
 * @param version Model 2 version.
 * @param level Error correction level indexed L, M, Q, H.
 * @return Number of data codewords.
 */
constexpr int DataCount(int version, int level) noexcept {
    return WordCount(version) -
           kQrBlockCounts[version - 1][level] * kQrParityCounts[version - 1][level];
}

static_assert(WordCount(1) == 26 && WordCount(7) == 196 && WordCount(40) == 3706);
static_assert(DataCount(40, 0) == 2956);

/**
 * @brief Distinguishes ASCII and validates Unicode sequences for byte mode.
 * @param text Borrowed payload.
 * @return Byte mode, UTF-8 ECI mode, or INVALID for malformed text.
 */
Mode ClassifyBytes(std::string_view text) noexcept {
    bool needsEci = false;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        if (lead < 128) {
            needsEci |= lead == 0;
            continue;
        }
        needsEci = true;
        if (lead < 0xc2 || lead > 0xf4) {
            return Mode::INVALID;
        }
        // Restrict the second byte to exclude overlong sequences, surrogates and values above
        // U+10FFFF.
        const std::size_t tail = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (text.size() - i < tail) {
            return Mode::INVALID;
        }
        const auto second = static_cast<unsigned char>(text[i]);
        if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second >= 0xa0) ||
            (lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second >= 0x90)) {
            return Mode::INVALID;
        }
        for (std::size_t j = 0; j < tail; ++j) {
            if ((static_cast<unsigned char>(text[i++]) & 0xc0) != 0x80) {
                return Mode::INVALID;
            }
        }
    }
    return needsEci ? Mode::UTF8 : Mode::BYTE;
}

/**
 * @brief Chooses the compact numeric or alphanumeric mode when the whole text fits its alphabet.
 * @param text Borrowed payload.
 * @return The selected mode, or INVALID for malformed UTF-8.
 */
Mode Classify(std::string_view text) noexcept {
    bool numeric = true;
    for (unsigned char byte : text) {
        const auto value = kAlphabet[byte];
        if (value == 255) {
            return ClassifyBytes(text);
        }
        numeric &= value < 10;
    }
    return numeric ? Mode::NUMERIC : Mode::ALPHANUMERIC;
}

/**
 * @brief Gets the width of the segment character count field.
 * @param mode Valid payload mode.
 * @param version QR version.
 * @return Number of bits.
 */
int CountWidth(Mode mode, int version) noexcept {
    const int group = (version >= 10) + (version >= 27);
    if (mode == Mode::NUMERIC) {
        return 10 + 2 * group;
    }
    if (mode == Mode::ALPHANUMERIC) {
        return 9 + 2 * group;
    }
    return version < 10 ? 8 : 16;
}

/**
 * @brief Calculates the packed length outside the mode and count fields.
 * @param mode Selected mode.
 * @param count Payload length in bytes.
 * @return Payload bit count, including the UTF-8 ECI segment when applicable.
 */
int PayloadBits(Mode mode, int count) noexcept {
    if (mode == Mode::NUMERIC) {
        return (10 * count + 2) / 3;
    }
    if (mode == Mode::ALPHANUMERIC) {
        return (11 * count + 1) / 2;
    }
    return 8 * count + (mode == Mode::UTF8 ? 12 : 0);
}

/**
 * @brief Appends fields in transmission order and flushes whole bytes to bounded local storage.
 */
class BitWriter {
public:

    /**
     * @brief Appends a field, most significant bit first.
     * @param value Unsigned field value, with zero bits beyond width.
     * @param width Bit width, at most 16.
     */
    void Write(unsigned value, int width) noexcept {
        pending_ = (pending_ << width) | value;
        bits_ += width;
        while (bits_ >= 8) {
            bits_ -= 8;
            bytes_[used_++] = static_cast<std::uint8_t>(pending_ >> bits_);
        }
    }

    /**
     * @brief Completes the terminator, byte alignment and alternating QR pad bytes.
     * @param capacity Available data codewords.
     * @return Data codewords, borrowed until this writer leaves scope.
     */
    std::span<const std::uint8_t> Finish(int capacity) noexcept {
        Write(0, std::min(4, capacity * 8 - used_ * 8 - bits_));
        Write(0, (8 - bits_) % 8);
        for (int i = used_; i < capacity; ++i) {
            bytes_[i] = ((i - used_) & 1) == 0 ? 0xec : 0x11;
        }
        return std::span(bytes_).first(capacity);
    }

private:

    /**
     * @brief Completed data bytes, the low pending bits, and their respective lengths.
     */
    std::array<std::uint8_t, DataCount(40, 0)> bytes_;
    unsigned                                   pending_ = 0;
    int                                        bits_    = 0;
    int                                        used_    = 0;
};

/**
 * @brief Writes the mode, count and encoded text to the data stream.
 * @param text Borrowed, validated UTF-8 bytes.
 * @param mode Selected text mode.
 * @param width Width of the segment count field.
 * @param writer Destination bit stream.
 */
void WritePayload(std::string_view text, Mode mode, int width, BitWriter& writer) noexcept {
    if (text.empty()) {
        return;
    }
    // ECI assignment 26 identifies UTF-8 and applies to the following byte segment.
    if (mode == Mode::UTF8) {
        writer.Write(0x71a, 12);
        mode = Mode::BYTE;
    }
    writer.Write(static_cast<unsigned>(mode), 4);
    writer.Write(static_cast<unsigned>(text.size()), width);
    if (mode == Mode::NUMERIC) {
        for (std::size_t i = 0; i < text.size(); i += 3) {
            const auto count = std::min<std::size_t>(3, text.size() - i);
            unsigned   value = 0;
            for (std::size_t j = 0; j < count; ++j) {
                value = 10 * value + static_cast<unsigned>(text[i + j] - '0');
            }
            writer.Write(value, static_cast<int>(3 * count + 1));
        }
    } else if (mode == Mode::ALPHANUMERIC) {
        const auto pairs = text.size() / 2;
        for (std::size_t i = 0; i < pairs; ++i) {
            const auto first  = kAlphabet[static_cast<unsigned char>(text[2 * i])];
            const auto second = kAlphabet[static_cast<unsigned char>(text[2 * i + 1])];
            writer.Write(45 * first + second, 11);
        }
        if ((text.size() & 1) != 0) {
            writer.Write(kAlphabet[static_cast<unsigned char>(text.back())], 6);
        }
    } else {
        for (unsigned char byte : text) {
            writer.Write(byte, 8);
        }
    }
}

/**
 * @brief GF(256) inverse lookup tables for the QR primitive polynomial.
 */
struct FieldTables {
    /**
     * @brief Repeated exponents and a zero-filled tail for products with a zero factor.
     */
    std::array<std::uint8_t, 2 * kZeroLog + 1> power_{};
    std::array<std::uint16_t, 256>             log_{};
};

/**
 * @brief Powers of two and their inverse indices under reduction by x^8 + x^4 + x^3 + x^2 + 1.
 */
constexpr auto kField = [] {
    FieldTables result;
    // Zero uses a separate index whose sum with any other index stays in the zero-filled tail.
    result.log_[0] = kZeroLog;
    unsigned value = 1;
    for (unsigned i = 0; i != 255; ++i) {
        result.power_[i]       = static_cast<std::uint8_t>(value);
        result.power_[i + 255] = result.power_[i];
        result.log_[value]     = static_cast<std::uint16_t>(i);
        value <<= 1;
        if (value >= 256) {
            value ^= 0x11d;
        }
    }
    return result;
}();

/**
 * @brief Logarithms of the monic divisors with roots alpha^0 through alpha^(degree - 1).
 */
constexpr auto kDivisorLogs = [] {
    std::array<std::array<std::uint8_t, kMaxParity + 1>, kMaxParity + 1> divisors{};
    divisors[0][0] = 1;
    // Multiply by one linear factor per degree and keep each resulting polynomial.
    for (int degree = 1; degree <= kMaxParity; ++degree) {
        divisors[degree][0] = 1;
        for (int i = 1; i <= degree; ++i) {
            const auto term     = divisors[degree - 1][i - 1];
            const auto product  = kField.power_[kField.log_[term] + degree - 1];
            divisors[degree][i] = static_cast<std::uint8_t>(divisors[degree - 1][i] ^ product);
        }
    }
    std::array<std::array<std::uint16_t, kMaxParity>, kMaxParity + 1> logs{};
    for (int degree = 1; degree <= kMaxParity; ++degree) {
        for (int i = 0; i < degree; ++i) {
            logs[degree][i] = kField.log_[divisors[degree][i + 1]];
        }
    }
    return logs;
}();

/**
 * @brief Divides a systematic data block by its generator using a fixed-size feedback register.
 * @param data Data words in one QR block.
 * @param parity Mutable span sized to the required number of parity words.
 */
void ComputeParity(std::span<const std::uint8_t> data, std::span<std::uint8_t> parity) noexcept {
    // Keep a zero sentinel at the end so every register step uses the same recurrence.
    std::array<std::uint8_t, kMaxParity + 1> state{};
    const auto*                              coefficients = kDivisorLogs[parity.size()].data();
    for (auto word : data) {
        const auto  feedback = word ^ state[0];
        const auto* products = kField.power_.data() + kField.log_[feedback];
        for (std::size_t j = 0; j < parity.size(); ++j) {
            state[j] = static_cast<std::uint8_t>(state[j + 1] ^ products[coefficients[j]]);
        }
    }
    std::copy_n(state.data(), parity.size(), parity.data());
}

/**
 * @brief Interleaves data and parity, placing extra words from the longer blocks after shared data.
 * @param data Padded payload in block order.
 * @param output Stream with version, level and final word count already set.
 */
void Interleave(std::span<const std::uint8_t> data, QrCodewords& output) noexcept {
    const int blocks    = kQrBlockCounts[output.version_ - 1][output.level_];
    const int parity    = kQrParityCounts[output.version_ - 1][output.level_];
    const int total     = static_cast<int>(data.size());
    const int common    = total / blocks;
    const int firstLong = blocks - total % blocks;
    int       consumed  = 0;
    for (int block = 0; block < blocks; ++block) {
        const bool longer = block >= firstLong;
        const auto input  = data.subspan(consumed, common + longer);
        consumed += common + longer;
        for (int i = 0; i < common; ++i) {
            output.bytes_[i * blocks + block] = input[i];
        }
        if (longer) {
            output.bytes_[common * blocks + block - firstLong] = input[common];
        }
        std::array<std::uint8_t, kMaxParity> words;
        ComputeParity(input, std::span(words).first(parity));
        for (int i = 0; i < parity; ++i) {
            output.bytes_[total + i * blocks + block] = words[i];
        }
    }
}

}  // namespace

/**
 * @brief Produces complete QR codewords at the smallest usable version.
 * @param text Borrowed text.
 * @param maxVersion Highest version supported by the requested canvas size.
 * @param correction Minimum error correction level.
 * @param output Destination for the interleaved codewords and metadata.
 * @return True if the input produces a symbol.
 */
bool EncodeQrCodewords(
    std::string_view  text,
    int               maxVersion,
    QrErrorCorrection correction,
    QrCodewords&      output) noexcept {
    const int level = static_cast<int>(correction);
    if (text.size() > kMaxDigits || level < 0 || level > 3) {
        return false;
    }
    const auto mode = Classify(text);
    if (mode == Mode::INVALID) {
        return false;
    }
    const int count       = static_cast<int>(text.size());
    const int payloadBits = PayloadBits(mode, count);
    for (int version = 1; version <= maxVersion; ++version) {
        const int width = CountWidth(mode, version);
        const int bits  = text.empty() ? 0 : 4 + width + payloadBits;
        if (count >= (1 << width) || bits > 8 * DataCount(version, level)) {
            continue;
        }

        // Raise redundancy only while it fits the already selected version.
        int actual = level;
        while (actual < 3 && bits <= 8 * DataCount(version, actual + 1)) {
            ++actual;
        }
        BitWriter writer;
        WritePayload(text, mode, width, writer);
        output.version_ = version;
        output.level_   = actual;
        output.size_    = WordCount(version);
        Interleave(writer.Finish(DataCount(version, actual)), output);
        return true;
    }
    return false;
}

}  // namespace XOS::BarcodeCreator::Detail

#endif  // XOS_BARCODE_CREATOR_HAS_QR
