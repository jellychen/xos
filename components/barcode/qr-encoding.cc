/**
 * @file qr-encoding.cc
 * @brief Transcodes QR text identically with or without platform conversion APIs.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "qr-encoding.h"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace XOS::Barcode::Detail {
namespace {

#include "encoding-tables.inc"

/**
 * @brief Encodes a Unicode scalar as UTF-8.
 * @param output Result buffer.
 * @param scalar Unicode scalar.
 * @return False for out-of-range values or surrogate code points.
 */
bool AppendScalar(std::string& output, std::uint32_t scalar) {
    if (scalar < 0x80) {
        output.push_back(static_cast<char>(scalar));
    } else if (scalar < 0x800) {
        output.push_back(static_cast<char>(0xc0 | (scalar >> 6)));
        output.push_back(static_cast<char>(0x80 | (scalar & 63)));
    } else if (scalar >= 0xd800 && scalar <= 0xdfff) {
        return false;
    } else if (scalar < 0x10000) {
        output.push_back(static_cast<char>(0xe0 | (scalar >> 12)));
        output.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 63)));
        output.push_back(static_cast<char>(0x80 | (scalar & 63)));
    } else if (scalar <= 0x10ffff) {
        output.push_back(static_cast<char>(0xf0 | (scalar >> 18)));
        output.push_back(static_cast<char>(0x80 | ((scalar >> 12) & 63)));
        output.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 63)));
        output.push_back(static_cast<char>(0x80 | (scalar & 63)));
    } else {
        return false;
    }
    return true;
}

/**
 * @brief Validates UTF-8, including the shortest representation and scalar range.
 * @param bytes Unclassified byte segment.
 * @return True if it can be copied as UTF-8.
 */
bool IsUtf8(std::span<const std::uint8_t> bytes) noexcept {
    for (std::size_t i = 0; i < bytes.size();) {
        const auto first = bytes[i++];
        if (first < 0x80) {
            continue;
        }
        if (first < 0xc2 || first > 0xf4) {
            return false;
        }
        const int length = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
        if (bytes.size() - i < static_cast<std::size_t>(length - 1)) {
            return false;
        }
        // These lead bytes have narrower second-byte ranges than ordinary continuations.
        const auto second = bytes[i];
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) {
            return false;
        }
        for (int j = 1; j < length; ++j) {
            if ((bytes[i++] & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Looks up a double-byte scalar in a dense range.
 * @param table Lookup indexed by lead and trail.
 * @param lead First input byte.
 * @param trail Second input byte.
 * @param firstLead Lowest indexed lead.
 * @param firstTrail Lowest indexed trail.
 * @param columns Number of trail slots per lead.
 * @return Scalar or zero for an unassigned or out-of-range pair.
 */
std::uint32_t LookupPair(
    std::span<const std::uint16_t> table,
    int                            lead,
    int                            trail,
    int                            firstLead,
    int                            firstTrail,
    int                            columns) noexcept {
    const int column = trail - firstTrail;
    const int index  = (lead - firstLead) * columns + column;
    return column >= 0 && column < columns && index >= 0 &&
                   static_cast<std::size_t>(index) < table.size()
               ? table[index]
               : 0;
}

/**
 * @brief Gets the unmapped-byte replacement table for a single-byte ECI.
 * @param eci Character set designator.
 * @return Table for bytes 0x80–0xFF, or null for another encoding.
 */
const std::uint16_t* SingleByteTable(int eci) noexcept {
    switch (eci) {
    case 0:
    case 2:  return kCp437;
    case 4:  return kIso2;
    case 5:  return kIso3;
    case 6:  return kIso4;
    case 7:  return kIso5;
    case 8:  return kIso6;
    case 9:  return kIso7;
    case 10: return kIso8;
    case 11: return kIso9;
    case 12: return kIso10;
    case 13: return kIso11;
    case 15: return kIso13;
    case 16: return kIso14;
    case 17: return kIso15;
    case 18: return kIso16;
    case 21: return kWindows1250;
    case 22: return kWindows1251;
    case 23: return kWindows1252;
    case 24: return kWindows1256;
    default: return nullptr;
    }
}

/**
 * @brief Classifies byte-mode data that has no ECI indicator.
 * @param bytes Borrowed segment bytes.
 * @return UTF-8, Shift JIS, or Latin-1 ECI.
 */
int GuessEncoding(std::span<const std::uint8_t> bytes) noexcept {
    if (IsUtf8(bytes)) {
        return 26;
    }
    // Require a valid Japanese byte sequence and evidence beyond isolated high Latin-1 bytes.
    int  run          = 0;
    int  katakana     = 0;
    int  pairs        = 0;
    bool shiftJisOnly = false;
    for (std::size_t i = 0; i < bytes.size();) {
        const auto byte = bytes[i++];
        if (byte < 0x80) {
            run      = 0;
            katakana = 0;
        } else if (byte >= 0xa1 && byte <= 0xdf) {
            katakana = std::max(katakana, ++run);
        } else {
            run = 0;
            if (i == bytes.size() || !LookupPair(kShiftJis, byte, bytes[i++], 0x81, 0x40, 189)) {
                return 3;
            }
            shiftJisOnly |= byte < 0xa0;
            ++pairs;
        }
        if (katakana >= 3) {
            shiftJisOnly = true;
        }
    }
    return shiftJisOnly || pairs >= 3 ? 20 : 3;
}

/**
 * @brief Reads one Unicode word from a fixed-width UTF-16 or UTF-32 byte sequence.
 * @param bytes Complete word.
 * @param little True for little-endian byte order.
 * @return Unsigned word value.
 */
std::uint32_t ReadWord(std::span<const std::uint8_t> bytes, bool little) noexcept {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        value = (value << 8) | bytes[little ? bytes.size() - 1 - i : i];
    }
    return value;
}

/**
 * @brief Transcodes UTF-16 or UTF-32, combining UTF-16 surrogate pairs.
 * @param output Result buffer.
 * @param bytes Input sequence.
 * @param eci UTF-16 or UTF-32 designator.
 * @return Whether all input words were valid.
 */
bool AppendUnicode(std::string& output, std::span<const std::uint8_t> bytes, int eci) {
    const std::size_t width  = eci >= 34 ? 4 : 2;
    const bool        little = eci == 33 || eci == 35;
    if (bytes.size() % width != 0) {
        return false;
    }
    for (std::size_t i = 0; i < bytes.size(); i += width) {
        auto scalar = ReadWord(bytes.subspan(i, width), little);
        if (width == 2 && scalar >= 0xd800 && scalar <= 0xdbff) {
            i += width;
            if (i == bytes.size()) {
                return false;
            }
            const auto low = ReadWord(bytes.subspan(i, width), little);
            if (low < 0xdc00 || low > 0xdfff) {
                return false;
            }
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + low - 0xdc00;
        }
        if (!AppendScalar(output, scalar)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Maps one four-byte GB 18030 index through its contiguous Unicode range.
 * @param index Linear index encoded by the four input bytes.
 * @return Scalar, or zero for a reserved index.
 */
std::uint32_t LookupGbRange(std::uint32_t index) noexcept {
    const auto it = std::lower_bound(
        std::begin(kGbRanges),
        std::end(kGbRanges),
        index,
        [](const auto& range, std::uint32_t value) { return range[1] < value; });
    return it != std::end(kGbRanges) && index >= (*it)[0] ? (*it)[2] + index - (*it)[0] : 0;
}

/**
 * @brief Appends a legacy East Asian encoding using byte-pair or GB 18030 range lookup.
 * @param output Result buffer.
 * @param bytes Input sequence.
 * @param eci East Asian character set designator.
 * @return Whether all sequences had a Unicode mapping.
 */
bool AppendEastAsian(std::string& output, std::span<const std::uint8_t> bytes, int eci) {
    for (std::size_t i = 0; i < bytes.size();) {
        const int lead = bytes[i++];
        if (lead < 0x80) {
            const int scalar = eci == 20 && lead == 0x5c   ? 0x00a5
                               : eci == 20 && lead == 0x7e ? 0x203e
                                                           : lead;
            if (!AppendScalar(output, scalar)) {
                return false;
            }
            continue;
        }
        if (eci == 20 && lead >= 0xa1 && lead <= 0xdf) {
            if (!AppendScalar(output, 0xff61 + lead - 0xa1)) {
                return false;
            }
            continue;
        }
        if (i == bytes.size()) {
            return false;
        }
        const int     trail  = bytes[i++];
        std::uint32_t scalar = 0;
        switch (eci) {
        case 20: scalar = LookupPair(kShiftJis, lead, trail, 0x81, 0x40, 189); break;
        case 28: scalar = LookupPair(kBig5, lead, trail, 0x81, 0x40, 191); break;
        case 29: scalar = LookupPair(kGb2312, lead, trail, 0xa1, 0xa1, 94); break;
        case 30: scalar = LookupPair(kEucKr, lead, trail, 0xa1, 0xa1, 94); break;
        case 31: scalar = LookupPair(kGb18030, lead, trail, 0x81, 0x40, 191); break;
        case 32:
            if (trail >= 0x30 && trail <= 0x39 && bytes.size() - i >= 2 && lead >= 0x81 &&
                lead <= 0xfe && bytes[i] >= 0x81 && bytes[i] <= 0xfe && bytes[i + 1] >= 0x30 &&
                bytes[i + 1] <= 0x39) {
                scalar = LookupGbRange(
                    (((lead - 0x81) * 10 + trail - 0x30) * 126 + bytes[i] - 0x81) * 10 +
                    bytes[i + 1] - 0x30);
                i += 2;
            } else {
                scalar = LookupPair(kGb18030, lead, trail, 0x81, 0x40, 191);
            }
            break;
        }
        if (scalar == 0 || !AppendScalar(output, scalar)) {
            return false;
        }
    }
    return true;
}

}  // namespace

/**
 * @brief Converts the QR segment without external conversion libraries.
 * @param output Payload being assembled.
 * @param bytes Segment bytes.
 * @param eci Encoding indicator, or -1 if the symbol did not specify one.
 * @return True when the bytes could be appended using the indicated encoding.
 */
bool AppendQrBytes(std::string& output, std::span<const std::uint8_t> bytes, int eci) {
    if (bytes.empty()) {
        return true;
    }
    const bool guessed = eci < 0;
    if (guessed) {
        eci = GuessEncoding(bytes);
    }
    if (eci == 899 || (eci == 26 && (guessed || IsUtf8(bytes)))) {
        output.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return true;
    }
    if (eci == 25 || (eci >= 33 && eci <= 35)) {
        return AppendUnicode(output, bytes, eci);
    }
    if (eci == 20 || (eci >= 28 && eci <= 32)) {
        return AppendEastAsian(output, bytes, eci);
    }
    const bool  latin = eci == 1 || eci == 3;
    const bool  ascii = eci == 27 || eci == 170;
    const auto* table = SingleByteTable(eci);
    if (!latin && !ascii && table == nullptr) {
        return false;
    }
    constexpr std::string_view kVariants = "#$@[\\]^`{|}~";
    for (auto byte : bytes) {
        if (ascii && (byte >= 0x80 || (eci == 170 && kVariants.find(static_cast<char>(byte)) !=
                                                         std::string_view::npos))) {
            return false;
        }
        const auto scalar = byte >= 0x80 && table ? table[byte - 0x80] : byte;
        if ((byte >= 0x80 && scalar == 0) || !AppendScalar(output, scalar)) {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
