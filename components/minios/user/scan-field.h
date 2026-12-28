/**
 * @file scan-field.h
 * @brief Field grammar and byte sets for formatted input.
 */

#ifndef MINIOS_USER_SCAN_FIELD_H
#define MINIOS_USER_SCAN_FIELD_H

#if MINIOS_MODULE_utf8
#include "user/character.h"
#endif
#include "user/include/limits.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Describes one conversion, initialized afresh after each percent sign.
 */
struct ScanField {
    /**
     * @brief Maximum input units, excluding leading white space.
     */
    size_t width_{SIZE_MAX};

    /**
     * @brief One-based positional argument or zero for sequential access.
     */
    unsigned index_{};

    /**
     * @brief Conversion character with C and S normalized to c and s.
     */
    char code_{};

    /**
     * @brief Length modifier, with H for hh and Q for ll.
     */
    char length_{};

    /**
     * @brief Suppressed fields consume input without consuming an argument.
     */
    bool suppress_{};

    /**
     * @brief Transfer a newly allocated character array to the caller on success.
     */
    bool allocate_{};

    /**
     * @brief Membership bits indexed by the unsigned value of a byte.
     */
    unsigned char set_[32]{};

#if MINIOS_MODULE_utf8
    /**
     * @brief Original scanset including a possible caret, borrowed from the format.
     */
    const char* members_{};

    /**
     * @brief Decodes a scanset endpoint without narrowing it to a byte.
     * @param cursor Current format position, advanced over one UTF-8 character.
     * @return Unicode scalar or UINT32_MAX for an invalid format.
     */
    [[nodiscard]] static uint32_t Endpoint(const char*& cursor) noexcept {
        mbstate_t state{};
        uint32_t  scalar{};
        while (*cursor) {
            const auto result = Feed(state, static_cast<unsigned char>(*cursor++), true, scalar);
            if (result != DecodeStatus::PARTIAL) {
                return result == DecodeStatus::READY ? scalar : UINT32_MAX;
            }
        }
        return UINT32_MAX;
    }

    /**
     * @brief Evaluates wide ranges without allocating a Unicode bitmap.
     * @param scalar Decoded input character.
     * @return True for a member of the possibly inverted scanset.
     */
    [[nodiscard]] bool ContainsWide(uint32_t scalar) const noexcept {
        const char* cursor   = members_;
        const bool  inverted = *cursor == '^';
        cursor += inverted;
        do {
            const auto first = Endpoint(cursor);
            if (first == UINT32_MAX) {
                return false;
            }
            auto last = first;
            if (*cursor == '-' && cursor[1] != ']') {
                const char* next = cursor + 1;
                const auto  end  = Endpoint(next);
                if (end == UINT32_MAX) {
                    return false;
                }
                if (end >= first) {
                    last   = end;
                    cursor = next;
                }
            }
            if (first <= scalar && scalar <= last) {
                return !inverted;
            }
        } while (*cursor != ']');
        return inverted;
    }
#endif

    /**
     * @brief Tests one byte against a parsed scanset.
     * @param byte Input in the range zero through 255.
     * @return True when the byte belongs to the scanset.
     */
    [[nodiscard]] bool Contains(unsigned byte) const noexcept {
        return (set_[byte >> 3] & (1U << (byte & 7))) != 0;
    }

    /**
     * @brief Compiles a byte set, treating an initial closing bracket as data.
     * @param cursor First byte after the opening bracket, advanced past the set.
     * @return True for a complete set with a closing delimiter.
     */
    [[nodiscard]] bool ParseSet(const char*& cursor) noexcept {
#if MINIOS_MODULE_utf8
        members_ = cursor;
#endif
        const bool inverted = *cursor == '^';
        cursor += inverted;
        do {
            if (!*cursor) {
                return false;
            }

            /*
             * Ascending ranges use byte order. A leading or trailing dash
             * belongs to the set literally, as does a descending separator.
             */
            const auto first = static_cast<unsigned char>(*cursor++);
            unsigned   last  = first;
            if (*cursor == '-' && cursor[1] && cursor[1] != ']' &&
                static_cast<unsigned char>(cursor[1]) >= first) {
                last = static_cast<unsigned char>(cursor[1]);
                cursor += 2;
            }
            for (unsigned value = first; value <= last; ++value) {
                set_[value >> 3] |= 1U << (value & 7);
            }
        } while (*cursor != ']');
        ++cursor;
        if (inverted) {
            for (auto& bits : set_) {
                bits = static_cast<unsigned char>(~bits);
            }
        }
        return true;
    }

    /**
     * @brief Parses a nonzero decimal width or position without wrapping.
     * @param cursor First candidate byte, advanced past any digits.
     * @return Parsed number, SIZE_MAX for omission or zero for invalid input.
     */
    [[nodiscard]] static size_t Number(const char*& cursor) noexcept {
        if (*cursor < '0' || *cursor > '9') {
            return SIZE_MAX;
        }

        size_t value = 0;
        do {
            const unsigned digit = *cursor++ - '0';
            if (value > SIZE_MAX / 10 || (value == SIZE_MAX / 10 && digit >= SIZE_MAX % 10)) {
                return 0;
            }
            value = value * 10 + digit;
        } while (*cursor >= '0' && *cursor <= '9');
        return value;
    }

    /**
     * @brief Parses one specification without reading the input source.
     * @param cursor Format just after the percent sign, advanced past the field.
     * @return True if the specification has valid arguments and modifiers.
     */
    [[nodiscard]] bool Parse(const char*& cursor) noexcept {
        /*
         * An initial number can be a width or an argument index. Suppression
         * is recognized only before a width.
         */
        width_ = Number(cursor);
        if (*cursor == '$') {
            if (width_ == 0 || width_ > NL_ARGMAX) {
                return false;
            }
            index_ = static_cast<unsigned>(width_);
            ++cursor;
            width_ = Number(cursor);
        } else if (*cursor == '*' && width_ == SIZE_MAX) {
            suppress_ = true;
            ++cursor;
            width_ = Number(cursor);
        }
        if (width_ == 0) {
            return false;
        }

        allocate_ = *cursor == 'm';
        cursor += allocate_;
        switch (*cursor) {
        case 'h':
        case 'l':
            length_ = *cursor++;
            if (*cursor == length_) {
                length_ = *cursor++ == 'h' ? 'H' : 'Q';
            }
            break;
        case 'j':
        case 'z':
        case 't':
        case 'L': length_ = *cursor++; break;
        default:  break;
        }

        if (!*cursor) {
            return false;
        }
        code_ = *cursor++;
        if (code_ == 'C' || code_ == 'S') {
            length_ = 'l';
            code_   = code_ == 'C' ? 'c' : 's';
        }
        if (code_ == 'c' && width_ == SIZE_MAX) {
            width_ = 1;
        }
        if (code_ == 'c' || code_ == 's' || code_ == '[') {
            return (!length_ || length_ == 'l') && (code_ != '[' || ParseSet(cursor));
        }
        return !allocate_;
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
