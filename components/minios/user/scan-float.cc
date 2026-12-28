/**
 * @file scan-float.cc
 * @brief Exact floating input with bounded working storage and one final rounding.
 */

#include "user/scan-float.h"

#include "user/integer-parse.h"
#include "user/scan-binary.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Every binary64 midpoint has fewer than 800 significant decimal digits.
 * Even for binary128, (2^114 - 1) * 5^16495 has fewer than 11600.
 * Past these bounds only a nonzero tail can affect midpoint rounding.
 * The limb bounds include the denominator, normalization and one carry.
 */
constexpr unsigned kDigits     = 800;
constexpr unsigned kWideDigits = 11600;
constexpr unsigned kWords      = 88;
constexpr unsigned kWideWords  = 1216;
static_assert(__LDBL_MANT_DIG__ == 53 || __LDBL_MANT_DIG__ == 64 || __LDBL_MANT_DIG__ == 113);

/**
 * @brief Parses one field while respecting the boundary of a nonseekable input.
 */
struct FloatReader {
    /**
     * @brief Active string or stream, borrowed through the conversion.
     */
    ScanInput& input_;

    /**
     * @brief Remaining field width, excluding skipped white space.
     */
    size_t remaining_;

    /**
     * @brief Native representation populated only after accepting a subject sequence.
     */
    ScanBinary& result_;

    /**
     * @brief Examines an input byte without reading beyond a width limit.
     * @return Unsigned byte or EOF on exhaustion.
     */
    [[nodiscard]] int Peek() const noexcept {
        return remaining_ ? input_.Peek() : EOF;
    }

    /**
     * @brief Charges the accepted byte to this field.
     */
    void Consume() noexcept {
        --remaining_;
        input_.Consume();
    }

    /**
     * @brief Consumes a punctuation character or letter, ignoring ASCII case.
     * @param expected Lowercase letter or an exact punctuation byte.
     * @return True if that byte was consumed.
     */
    [[nodiscard]] bool Accept(int expected) noexcept {
        if (tolower(Peek()) != expected) {
            return false;
        }
        Consume();
        return true;
    }

    /**
     * @brief Consumes the longest matching prefix of a special name.
     * @param word Lowercase sequence to recognize.
     * @return True only for a complete match.
     */
    [[nodiscard]] bool Word(const char* word) noexcept {
        while (*word) {
            if (!Accept(*word++)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Parses the optional NaN payload or suffix of infinity.
     * @param nan True for a NaN subject sequence.
     * @return Match for a complete name, otherwise a matching failure.
     */
    [[nodiscard]] ScanResult Special(bool nan) noexcept {
        if (nan) {
            if (!Word("nan")) {
                return ScanResult::MISMATCH;
            }
            if (Accept('(')) {
                while (isalnum(Peek()) || Peek() == '_') {
                    Consume();
                }
                if (!Accept(')')) {
                    return ScanResult::MISMATCH;
                }
            }
        } else if (!Word("inf") || (Accept('i') && !Word("nity"))) {
            return ScanResult::MISMATCH;
        }
        result_.Special(nan);
        return ScanResult::MATCH;
    }

    /**
     * @brief Extends the workspace only for unusually long or extreme extended inputs.
     * @param top Numerator accumulated so far in the small workspace.
     * @return False if the extra limbs could not be reserved.
     */
    [[nodiscard]] bool Expand(ScanLimbs& top) noexcept {
        if (!input_.pending_) {
            input_.pending_ = malloc(2 * kWideWords * sizeof(uint32_t));
            if (!input_.pending_) {
                return false;
            }
            auto* words = static_cast<uint32_t*>(input_.pending_);
            for (unsigned i = 0; i < top.count_; ++i) {
                words[i] = top.words_[i];
            }
            top.words_ = words;
        }
        return true;
    }

    /**
     * @brief Reads a signed exponent, saturating only past all significant offsets.
     * @param scale Decimal or binary scale adjusted for the radix point.
     * @return True after at least one exponent digit.
     */
    [[nodiscard]] bool Exponent(int64_t& scale) noexcept {
        const bool negative = Accept('-');
        if (!negative) {
            static_cast<void>(Accept('+'));
        }
        if (!isdigit(Peek())) {
            return false;
        }

        /*
         * Cap before multiplying. Even a full 32-bit input window of
         * hexadecimal digits cannot cancel an exponent of this magnitude.
         */
        int64_t value = 0;
        do {
            if (value < (int64_t(1) << 55)) {
                value = value * 10 + Peek() - '0';
            }
            Consume();
        } while (isdigit(Peek()));
        scale += negative ? -value : value;
        return true;
    }

    /**
     * @brief Separates the decimal power into an exact ratio and a power of two.
     * @return Match for a complete field, otherwise its input or matching failure.
     */
    [[nodiscard]] ScanResult Read() noexcept {
        result_.negative_ = Accept('-');
        if (!result_.negative_) {
            static_cast<void>(Accept('+'));
        }
        const int letter = tolower(Peek());
        if (letter == 'i' || letter == 'n') {
            return Special(letter == 'n');
        }

        /*
         * Skip leading zeros without using digit capacity. A leading zero
         * followed by x instead requires at least one hexadecimal digit.
         */
        const bool     zero  = Accept('0');
        const bool     hex   = zero && Accept('x');
        const bool     wide  = result_.precision_ > 53;
        const unsigned limit = hex ? 32 : wide ? kWideDigits : kDigits;
        const unsigned radix = hex ? 16 : 10;
        uint32_t       workspace[2 * kWords];
        ScanLimbs      top{workspace};
        bool           matched = zero && !hex;
        bool           point   = false;
        bool           sticky  = false;
        int64_t        scale   = 0;
        unsigned       digits  = 0;
        for (;;) {
            if (!point && Accept('.')) {
                point = true;
                continue;
            }
            const unsigned digit = Digit(Peek());
            if (digit >= radix) {
                break;
            }
            matched = true;
            scale -= point;
            if (digits == limit) {
                sticky |= digit != 0;
                ++scale;
            } else if (digits || digit) {
                if (digits == kDigits && !Expand(top)) {
                    return input_.Fail(ENOMEM);
                }
                top.Multiply(radix, digit);
                ++digits;
            }
            Consume();
        }
        if (hex) {
            scale *= 4;
        }
        if (!matched || (Accept(hex ? 'p' : 'e') && !Exponent(scale))) {
            return ScanResult::MISMATCH;
        }
        if (!digits) {
            return ScanResult::MATCH;
        }

        /*
         * Reject magnitudes outside the widest possible rounding interval
         * before constructing powers of five. Hexadecimal input is already
         * a power-of-two ratio and needs no radix conversion.
         */
        const int64_t order = hex ? scale + top.Bits() : scale + digits;
        const int     upper = hex ? 16384 : wide ? 4933 : 309;
        const int     lower = hex ? -16495 : wide ? -4966 : -324;
        if (order > upper || order < lower) {
            result_.Range(order > upper);
            return ScanResult::MATCH;
        }

        if (!hex && (order > kDigits || scale < -1124) && !Expand(top)) {
            return input_.Fail(ENOMEM);
        }
        ScanLimbs bottom{top.words_ + (input_.pending_ ? kWideWords : kWords), 1};
        bottom.words_[0] = 1;
        if (!hex) {
            if (scale > 0) {
                top.Scale(static_cast<unsigned>(scale));
            } else {
                bottom.Scale(static_cast<unsigned>(-scale));
            }
        }
        result_.Round(top, bottom, static_cast<int>(scale), sticky);
        return ScanResult::MATCH;
    }
};

}  // namespace

/**
 * @brief Reads a decimal, hexadecimal or special floating-point value in the C locale.
 * @param input Source after any leading white space.
 * @param field Field width and target representation.
 * @param arguments Cursor at the destination, unused for suppressed fields.
 * @return Match, incomplete prefix or insufficient working storage.
 */
ScanResult ScanFloat(ScanInput& input, const ScanField& field, va_list& arguments) noexcept {
    const int precision = field.length_ == 'L' ? __LDBL_MANT_DIG__ : field.length_ == 'l' ? 53 : 24;
    ScanBinary       value{precision, precision == 24 ? 127 : precision == 53 ? 1023 : 16383};
    FloatReader      reader{input, field.width_, value};
    const ScanResult status = reader.Read();
    if (input.pending_) {
        const int saved = errno;
        free(input.pending_);
        input.pending_ = nullptr;
        errno          = saved;
    }
    if (status == ScanResult::MATCH && !field.suppress_) {
        value.Store(field.length_, arguments);
    }
    return status;
}

}  // namespace XOS::MiniOS::Detail
