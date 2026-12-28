/**
 * @file converter.cc
 * @brief Incremental Unicode and single-byte conversions without intermediate string allocations.
 */

#include "user/converter.h"

#include "user/character.h"
#include "user/include/errno.h"
#include "user/include/string.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief An input signature changes byte order without producing a character.
 */
constexpr uint32_t kSignature = 0x110000;

/**
 * @brief Accepted spelling paired with its wire representation.
 */
struct EncodingName {
    /**
     * @brief Upper-case spelling shown by the utility.
     */
    const char* text_;

    /**
     * @brief Encoding shared with any alternate spellings.
     */
    Codeset code_;
};

constexpr EncodingName kNames[] = {
    {"ASCII", Codeset::ASCII}, {"US-ASCII", Codeset::ASCII},
    {"ISO-8859-1", Codeset::LATIN1}, {"ISO8859-1", Codeset::LATIN1},
    {"LATIN1", Codeset::LATIN1}, {"UTF-8", Codeset::UTF8}, {"UTF8", Codeset::UTF8},
    {"UTF-16", Codeset::UTF16}, {"UTF-16BE", Codeset::UTF16BE}, {"UTF-16LE", Codeset::UTF16LE},
    {"UTF-32", Codeset::UTF32}, {"UTF-32BE", Codeset::UTF32BE}, {"UTF-32LE", Codeset::UTF32LE}
};

/**
 * @brief Compares a bounded ASCII codeset name independently of the current locale.
 * @param text Borrowed input, possibly followed by a suffix.
 * @param length Bytes in the name excluding any suffix.
 * @param expected Upper-case spelling.
 * @return True for an exact, case-insensitive match.
 */
[[nodiscard]] bool Matches(const char* text, size_t length, const char* expected) noexcept {
    for (size_t i = 0; i < length; ++i) {
        const char value = text[i];
        const int upper = value >= 'a' && value <= 'z' ? value - 'a' + 'A' : value;
        if (!expected[i] || expected[i] != upper) {
            return false;
        }
    }
    return !expected[length];
}

/**
 * @brief Resolves a complete codeset name without matching a prefix.
 * @param text Name to parse.
 * @param length Bytes in the name.
 * @return Known encoding or UNKNOWN.
 */
[[nodiscard]] Codeset Lookup(const char* text, size_t length) noexcept {
    for (const auto& name : kNames) {
        if (Matches(text, length, name.text_)) {
            return name.code_;
        }
    }
    return Codeset::UNKNOWN;
}

/**
 * @brief Reads an unaligned code unit without host byte order assumptions.
 * @param bytes Start of the complete code unit.
 * @param width Two or four bytes.
 * @param little True for least significant byte first.
 * @return Numeric value of the unit.
 */
[[nodiscard]] uint32_t ReadUnit(const char* bytes, unsigned width, bool little) noexcept {
    uint32_t unit = 0;
    for (unsigned i = 0; i < width; ++i) {
        unit = (unit << 8) | static_cast<unsigned char>(bytes[little ? width - i - 1 : i]);
    }
    return unit;
}

/**
 * @brief Decodes one scalar or signature without consuming a partial prefix.
 * @param code Candidate encoding, resolved to explicit byte order on first use.
 * @param input First byte of the nonempty input.
 * @param available Bytes available for the next character.
 * @param scalar Receives the Unicode value or kSignature.
 * @param used Bytes in the character or the malformed subpart to skip during recovery.
 * @return Zero, EINVAL for an incomplete prefix or EILSEQ for malformed input.
 */
[[nodiscard]] int Read(Codeset& code, const char* input, size_t available,
                       uint32_t& scalar, unsigned& used) noexcept {
    used = 1;
    if (code == Codeset::ASCII || code == Codeset::LATIN1) {
        scalar = static_cast<unsigned char>(*input);
        return code == Codeset::ASCII && scalar > 127 ? EILSEQ : 0;
    }
    if (code == Codeset::UTF8) {
        mbstate_t state{};
        for (size_t i = 0; i < available; ++i) {
            const auto status = Feed(state, static_cast<unsigned char>(input[i]), true, scalar);
            if (status == DecodeStatus::INVALID) {
                /*
                 * A rejected continuation may start the next valid character.
                 */
                used = i ? static_cast<unsigned>(i) : 1;
                return EILSEQ;
            }
            if (status == DecodeStatus::READY) {
                used = static_cast<unsigned>(i + 1);
                return 0;
            }
        }
        return EINVAL;
    }

    const bool pair = code == Codeset::UTF16 || code == Codeset::UTF16BE ||
                      code == Codeset::UTF16LE;
    used = pair ? 2 : 4;
    if (available < used) {
        return EINVAL;
    }
    const bool little = code == Codeset::UTF16LE || code == Codeset::UTF32LE;
    scalar = ReadUnit(input, used, little);
    if (code == Codeset::UTF16 || code == Codeset::UTF32) {
        code = pair ? Codeset::UTF16BE : Codeset::UTF32BE;
        if (scalar == (pair ? 0xfffeU : 0xfffe0000U)) {
            code = pair ? Codeset::UTF16LE : Codeset::UTF32LE;
            scalar = kSignature;
            return 0;
        }
        if (scalar == 0xfeff) {
            scalar = kSignature;
            return 0;
        }
    }

    if (pair && scalar >= 0xd800 && scalar < 0xdc00) {
        if (available < 4) {
            return EINVAL;
        }
        const auto low = ReadUnit(input + 2, 2, little);
        if (low < 0xdc00 || low > 0xdfff) {
            return EILSEQ;
        }
        scalar = 0x10000 + ((scalar - 0xd800) << 10) + low - 0xdc00;
        used = 4;
    }
    return scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff) ? EILSEQ : 0;
}

/**
 * @brief Stores a two-byte or four-byte unit in an unaligned scratch buffer.
 * @param bytes First byte of the destination.
 * @param unit Numeric value, least significant width bytes used.
 * @param width Two or four bytes.
 * @param little True to emit the least significant byte first.
 */
void WriteUnit(char* bytes, uint32_t unit, unsigned width, bool little) noexcept {
    for (unsigned i = 0; i < width; ++i) {
        bytes[little ? i : width - 1 - i] = static_cast<char>(unit & 0xff);
        unit >>= 8;
    }
}

/**
 * @brief Chooses a printable approximation for single-byte output.
 * @param scalar Valid Unicode character absent from the output repertoire.
 * @return A static ASCII sequence, or a question mark when no approximation is available.
 */
[[nodiscard]] const char* Approximate(uint32_t scalar) noexcept {
    if (scalar >= 0xc0 && scalar <= 0xff) {
        /*
         * Each entry below is one independent, terminated Latin-1 approximation.
         */
        constexpr const char* kLatin[] = {
            "A","A","A","A","A","A","AE","C","E","E","E","E","I","I","I","I",
            "D","N","O","O","O","O","O","x","O","U","U","U","U","Y","TH","ss",
            "a","a","a","a","a","a","ae","c","e","e","e","e","i","i","i","i",
            "d","n","o","o","o","o","o","/","o","u","u","u","u","y","th","y"
        };
        return kLatin[scalar - 0xc0];
    }
    switch (scalar) {
    case 0x00a0: return " ";
    case 0x00a9: return "(C)";
    case 0x00ae: return "(R)";
    case 0x0152: return "OE";
    case 0x0153: return "oe";
    case 0x2013: return "-";
    case 0x2014: return "--";
    case 0x2018:
    case 0x2019: return "'";
    case 0x201c:
    case 0x201d: return "\"";
    case 0x2026: return "...";
    case 0x20ac: return "EUR";
    default: return "?";
    }
}

/**
 * @brief Encodes a scalar in scratch space so a full output buffer cannot split it.
 * @param bytes At least eight bytes, including room for an initial signature.
 * @param code Target codeset.
 * @param first True until the first character has been written.
 * @param scalar Valid Unicode scalar already representable in the target.
 * @return Encoded length in bytes.
 */
[[nodiscard]] unsigned Write(char* bytes, Codeset code, bool first, uint32_t scalar) noexcept {
    if (code == Codeset::UTF8) {
        return Encode(bytes, scalar, true);
    }
    if (code == Codeset::LATIN1 || code == Codeset::ASCII) {
        bytes[0] = static_cast<char>(scalar);
        return 1;
    }

    const bool pair = code == Codeset::UTF16 || code == Codeset::UTF16LE ||
                      code == Codeset::UTF16BE;
    const bool little = code == Codeset::UTF16LE || code == Codeset::UTF32LE;
    const unsigned width = pair ? 2 : 4;
    unsigned size = 0;
    if (first && (code == Codeset::UTF16 || code == Codeset::UTF32)) {
        WriteUnit(bytes, 0xfeff, width, false);
        size = width;
    }
    if (pair && scalar >= 0x10000) {
        scalar -= 0x10000;
        WriteUnit(bytes + size, 0xd800 + (scalar >> 10), 2, little);
        size += 2;
        scalar = 0xdc00 + (scalar & 1023);
    }
    WriteUnit(bytes + size, scalar, width, little);
    return size + width;
}

}  // namespace

/**
 * @brief Enumerates converter spellings without duplicating the table in the command.
 * @param index Zero-based name index.
 * @return Borrowed name or null at the end.
 */
const char* CodesetName(size_t index) noexcept {
    return index < sizeof(kNames) / sizeof(*kNames) ? kNames[index].text_ : nullptr;
}

/**
 * @brief Resolves input, output and a single output indicator before publishing any state.
 * @param tocode Destination name with an optional indicator.
 * @param fromcode Plain source name.
 * @return True when the converter has been initialized.
 */
bool Converter::Open(const char* tocode, const char* fromcode) noexcept {
    if (!tocode || !fromcode) {
        return false;
    }
    const auto* suffix = strchr(tocode, '/');
    const auto source = Lookup(fromcode, strlen(fromcode));
    const auto target = Lookup(tocode, suffix ? static_cast<size_t>(suffix - tocode) : strlen(tocode));
    if (source == Codeset::UNKNOWN || target == Codeset::UNKNOWN) {
        return false;
    }

    auto policy = ConversionPolicy::REPLACE;
    if (suffix) {
        const auto size = strlen(suffix);
        if (Matches(suffix, size, "//IGNORE")) {
            policy = ConversionPolicy::IGNORE;
        } else if (Matches(suffix, size, "//NON_IDENTICAL_DISCARD")) {
            policy = ConversionPolicy::DISCARD;
        } else if (Matches(suffix, size, "//TRANSLIT")) {
            policy = ConversionPolicy::TRANSLITERATE;
        } else {
            return false;
        }
    }
    *this = {source, source, target, policy, false};
    return true;
}

/**
 * @brief Resets byte order and signature state without changing conversion policy.
 */
void Converter::Reset() noexcept {
    active_ = source_;
    started_ = false;
}

/**
 * @brief Commits only whole characters, including any generated output signature.
 * @param input First unread byte.
 * @param available Remaining source byte count.
 * @param output First free output byte.
 * @param space Remaining output byte count.
 * @param damaged Optional sticky utility diagnostic for malformed or substituted data.
 * @param final True for the utility's final chunk.
 * @return Non-identical character count or SIZE_MAX with errno set.
 */
size_t Converter::Convert(char*& input, size_t& available, char*& output, size_t& space,
                          bool* damaged, bool final) noexcept {
    size_t changed = 0;
    while (available) {
        /*
         * The low half is identical in all three byte encodings. Stop at
         * the first non-ASCII byte even for an identity UTF-8 conversion.
         */
        if (active_ <= Codeset::UTF8 && target_ <= Codeset::UTF8 && space) {
            const size_t limit = available < space ? available : space;
            size_t count = 0;
            while (count < limit && static_cast<unsigned char>(input[count]) < 128) {
                ++count;
            }
            if (count) {
                __builtin_memcpy(output, input, count);
                input += count;
                output += count;
                available -= count;
                space -= count;
                started_ = true;
                continue;
            }
        }

        auto next = active_;
        uint32_t scalar{};
        unsigned used{};
        const auto error = Read(next, input, available, scalar, used);
        const bool missing = (target_ == Codeset::ASCII && scalar > 127) ||
                             (target_ == Codeset::LATIN1 && scalar > 255);
        const bool signature = !error && scalar == kSignature;
        const bool loss = !signature && (error || missing);
        char bytes[8];
        size_t size = 0;
        if (error) {
            if (error == EINVAL && !final) {
                errno = EINVAL;
                return SIZE_MAX;
            }
            if (!damaged && policy_ != ConversionPolicy::IGNORE) {
                errno = error;
                return SIZE_MAX;
            }
            if (error == EINVAL) {
                used = static_cast<unsigned>(available);
            }
            if (policy_ != ConversionPolicy::IGNORE) {
                size = Write(bytes, target_, !started_, '?');
            }
        } else if (!signature && !missing) {
            size = Write(bytes, target_, !started_, scalar);
        } else if (!signature && policy_ != ConversionPolicy::DISCARD &&
                   policy_ != ConversionPolicy::IGNORE) {
            const char* text = policy_ == ConversionPolicy::TRANSLITERATE ? Approximate(scalar) : "?";
            size = strlen(text);
            __builtin_memcpy(bytes, text, size);
        }

        if (size > space) {
            errno = E2BIG;
            return SIZE_MAX;
        }
        if (size) {
            __builtin_memcpy(output, bytes, size);
            output += size;
            space -= size;
            started_ = true;
        }
        active_ = next;
        input += used;
        available -= used;
        if (loss) {
            changed += !error;
            if (damaged) {
                *damaged = true;
            }
        }
    }
    return changed;
}

}  // namespace XOS::MiniOS::Detail
