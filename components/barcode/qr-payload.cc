/**
 * @file qr-payload.cc
 * @brief Reads length-limited Numeric, Alphanumeric, Byte, Kanji and Hanzi QR segments.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "qr-payload.h"

#include "qr-encoding.h"
#include "qr-layout.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Reads bits most-significant first and remembers a read past the input.
 */
class BitInput {
public:

    /**
     * @brief Borrows one corrected segment stream.
     * @param bytes Data codewords.
     */
    explicit BitInput(std::span<const std::uint8_t> bytes) noexcept : bytes_(bytes) {
    }

    /**
     * @brief Reads a short unsigned field.
     * @param count Field width in bits, at most 16.
     * @return Field value, or zero after an overrun.
     */
    [[nodiscard]] unsigned Read(int count) noexcept {
        if (count > Available()) {
            valid_ = false;
            return 0;
        }
        unsigned value = 0;
        while (count != 0) {
            const int offset = bit_ & 7;
            const int take   = std::min(count, 8 - offset);
            value =
                (value << take) | ((bytes_[bit_ / 8] >> (8 - offset - take)) & ((1u << take) - 1));
            bit_ += take;
            count -= take;
        }
        return value;
    }

    /**
     * @brief Gets the number of unread bits.
     * @return Number of remaining bits.
     */
    [[nodiscard]] int Available() const noexcept {
        return static_cast<int>(bytes_.size() * 8) - bit_;
    }

    /**
     * @brief Reports whether every read stayed inside the stream.
     * @return True if no read overran the input.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        return valid_;
    }

private:

    /**
     * @brief Borrowed stream, current bit position, and sticky bounds status.
     */
    std::span<const std::uint8_t> bytes_;
    int                           bit_   = 0;
    bool                          valid_ = true;
};

/**
 * @brief QR alphanumeric character repertoire, indexed by 6-bit or paired 11-bit fields.
 */
constexpr std::string_view kAlphanumeric = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

/**
 * @brief Reads a variable-length ECI designator.
 * @param input Segment bit stream.
 * @return ECI value, or -1 for an invalid prefix.
 */
int ReadEci(BitInput& input) noexcept {
    const auto prefix = input.Read(8);
    if ((prefix & 0x80) == 0) {
        return prefix;
    }
    if ((prefix & 0xc0) == 0x80) {
        return ((prefix & 0x3f) << 8) | input.Read(8);
    }
    if ((prefix & 0xe0) == 0xc0) {
        return ((prefix & 0x1f) << 16) | input.Read(16);
    }
    return -1;
}

/**
 * @brief Expands digit groups encoded in 10, 7, or 4 bits.
 * @param output Payload string.
 * @param input Source bits.
 * @param count Number of digits in the segment.
 * @return Whether each group fits its decimal digit count.
 */
bool AppendNumeric(std::string& output, BitInput& input, int count) {
    while (count != 0) {
        const int digits = std::min(count, 3);
        const int limit  = digits == 3 ? 1000 : digits == 2 ? 100 : 10;
        auto      value  = input.Read(3 * digits + 1);
        if (value >= static_cast<unsigned>(limit) || !input.IsValid()) {
            return false;
        }
        std::array<char, 3> group{};
        for (int i = digits - 1; i >= 0; --i) {
            group[i] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
        output.append(group.data(), digits);
        count -= digits;
    }
    return true;
}

/**
 * @brief Expands alphanumeric groups and applies GS1 percent escaping.
 * @param output Payload string.
 * @param input Source bits.
 * @param count Character count.
 * @param gs1 Whether FNC1 escaping is active.
 * @return True for a well-formed segment.
 */
bool AppendAlphanumeric(std::string& output, BitInput& input, int count, bool gs1) {
    const auto begin = output.size();
    while (count >= 2) {
        const auto pair = input.Read(11);
        if (pair >= 45 * 45 || !input.IsValid()) {
            return false;
        }
        output.push_back(kAlphanumeric[pair / 45]);
        output.push_back(kAlphanumeric[pair % 45]);
        count -= 2;
    }
    if (count != 0) {
        const auto last = input.Read(6);
        if (last >= kAlphanumeric.size() || !input.IsValid()) {
            return false;
        }
        output.push_back(kAlphanumeric[last]);
    }
    if (gs1) {
        auto write = begin;
        for (auto read = begin; read < output.size(); ++read) {
            auto value = output[read];
            if (value == '%') {
                if (read + 1 < output.size() && output[read + 1] == '%') {
                    ++read;
                } else {
                    value = '\x1d';
                }
            }
            output[write++] = value;
        }
        output.resize(write);
    }
    return true;
}

/**
 * @brief Reconstructs each 13-bit Hanzi or Kanji value as its legacy byte pair.
 * @param output Payload string.
 * @param input Borrowed segment bits.
 * @param count Number of encoded characters.
 * @param hanzi True for GB 2312 Hanzi, false for Shift JIS Kanji.
 * @return True when every reconstructed pair maps to text.
 */
bool AppendIdeographs(std::string& output, BitInput& input, int count, bool hanzi) {
    if (count > input.Available() / 13) {
        return false;
    }
    std::array<std::uint8_t, kMaxQrCodewords> bytes;
    const unsigned                            radix = hanzi ? 96 : 192;
    for (int i = 0; i < count; ++i) {
        const auto value = input.Read(13);
        auto       word  = ((value / radix) << 8) | (value % radix);
        if (hanzi) {
            word += value < 960 ? 0xa1a1 : 0xa6a1;
        } else {
            word += word < 0x1f00 ? 0x8140 : 0xc140;
        }
        bytes[2 * i]     = static_cast<std::uint8_t>(word >> 8);
        bytes[2 * i + 1] = static_cast<std::uint8_t>(word);
    }
    return AppendQrBytes(output, std::span(bytes).first(2 * count), hanzi ? 29 : 20);
}

/**
 * @brief Copies a byte segment out of a possibly unaligned bit stream.
 * @param output Payload string.
 * @param input Borrowed segment bits.
 * @param count Number of bytes.
 * @param eci Active character interpretation.
 * @return True when the segment is present and decodable.
 */
bool AppendBytes(std::string& output, BitInput& input, int count, int eci) {
    if (count > input.Available() / 8) {
        return false;
    }
    std::array<std::uint8_t, kMaxQrCodewords> bytes;
    for (int i = 0; i < count; ++i) {
        bytes[i] = static_cast<std::uint8_t>(input.Read(8));
    }
    return AppendQrBytes(output, std::span(bytes).first(count), eci);
}

}  // namespace

/**
 * @brief Reads QR segments until the terminator or the last complete mode field.
 * @param codewords Corrected data codewords.
 * @param version QR version.
 * @return Owned payload, or std::nullopt for an invalid stream.
 */
std::optional<std::string> ReadQrPayload(std::span<const std::uint8_t> codewords, int version) {
    BitInput    input(codewords);
    std::string output;
    // Character count fields change at versions 10 and 27.
    const int group = version < 10 ? 0 : version < 27 ? 1 : 2;
    int       eci   = -1;
    bool      gs1   = false;
    while (input.Available() >= 4) {
        const auto mode  = input.Read(4);
        bool       valid = true;
        switch (mode) {
        case 0: return output;
        case 1: valid = AppendNumeric(output, input, input.Read(10 + 2 * group)); break;
        case 2: valid = AppendAlphanumeric(output, input, input.Read(9 + 2 * group), gs1); break;
        case 3: (void)input.Read(16); break;  // Structured append position and parity.
        case 4: valid = AppendBytes(output, input, input.Read(group == 0 ? 8 : 16), eci); break;
        case 5: gs1 = true; break;
        case 7:
            eci   = ReadEci(input);
            valid = eci >= 0;
            break;
        case 8: valid = AppendIdeographs(output, input, input.Read(8 + 2 * group), false); break;
        case 9:
            gs1 = true;
            (void)input.Read(8);  // FNC1 application indicator.
            break;
        case 13:
            valid = input.Read(4) == 1 &&
                    AppendIdeographs(output, input, input.Read(8 + 2 * group), true);
            break;
        default: return std::nullopt;
        }
        if (!valid || !input.IsValid()) {
            return std::nullopt;
        }
    }
    return output;
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
