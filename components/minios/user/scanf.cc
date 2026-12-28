/**
 * @file scanf.cc
 * @brief Formatted input from C strings or locked streams.
 */

#include "user/include/stdio.h"

#include "user/character.h"
#include "user/include/pthread.h"
#include "user/integer-parse.h"
#include "user/scan-float.h"

namespace {

using XOS::MiniOS::Detail::DecodeStatus;
using XOS::MiniOS::Detail::Digit;
using XOS::MiniOS::Detail::Feed;
using XOS::MiniOS::Detail::ScanField;
using XOS::MiniOS::Detail::ScanInput;
using XOS::MiniOS::Detail::ScanResult;

/**
 * @brief Assigns a magnitude with the destination's exact signedness and width.
 * @param arguments Cursor at the next destination pointer.
 * @param sign True for a signed conversion.
 * @param value Converted bits including any sign in unsigned arithmetic.
 */
template <typename Signed, typename Unsigned>
void Store(va_list& arguments, bool sign, uintmax_t value) noexcept {
    if (sign) {
        *va_arg(arguments, Signed*) = static_cast<Signed>(value);
    } else {
        *va_arg(arguments, Unsigned*) = static_cast<Unsigned>(value);
    }
}

/**
 * @brief Selects a typed destination after a successful integer conversion.
 * @param arguments Cursor at the requested argument.
 * @param field Parsed length and conversion.
 * @param value Integer bits or a byte count.
 */
void StoreInteger(va_list& arguments, const ScanField& field, uintmax_t value) noexcept {
    if (field.suppress_) {
        return;
    }
    if (field.code_ == 'p') {
        *va_arg(arguments, void**) = reinterpret_cast<void*>(static_cast<uintptr_t>(value));
        return;
    }

    /*
     * The underlying type of size_t can differ from unsigned long on ILP32.
     * Use its actual signed counterpart for %zd and the inverse for %tu.
     */
    const bool sign = field.code_ == 'i' || field.code_ == 'd' || field.code_ == 'n';
    switch (field.length_) {
    case 'H': Store<signed char, unsigned char>(arguments, sign, value); break;
    case 'h': Store<short, unsigned short>(arguments, sign, value); break;
    case 'l': Store<long, unsigned long>(arguments, sign, value); break;
    case 'Q': Store<long long, unsigned long long>(arguments, sign, value); break;
    case 'j': Store<intmax_t, uintmax_t>(arguments, sign, value); break;
    case 'z':
        if constexpr (__is_same(size_t, unsigned int)) {
            Store<int, size_t>(arguments, sign, value);
        } else {
            Store<long, size_t>(arguments, sign, value);
        }
        break;
    case 't':
        if constexpr (__is_same(ptrdiff_t, int)) {
            Store<ptrdiff_t, unsigned int>(arguments, sign, value);
        } else {
            Store<ptrdiff_t, unsigned long>(arguments, sign, value);
        }
        break;
    default: Store<int, unsigned int>(arguments, sign, value); break;
    }
}

/**
 * @brief Consumes the longest possible prefix of one integer field.
 * @param input Source positioned past leading white space.
 * @param field Field with a positive maximum width.
 * @param arguments Sequential or positioned list of destinations.
 * @return Matching failure for an incomplete sign or hexadecimal prefix.
 */
[[nodiscard]] ScanResult
Integer(ScanInput& input, const ScanField& field, va_list& arguments) noexcept {
    size_t     remaining = field.width_;
    const bool negative  = input.Peek() == '-';
    if (field.code_ != 'p' && (negative || input.Peek() == '+')) {
        input.Consume();
        --remaining;
    }

    /*
     * Unlike a string conversion, a scanner owns an incomplete prefix.
     * Keep exactly the first byte which cannot extend that prefix.
     */
    const bool automatic = field.code_ == 'i';
    const bool hex       = field.code_ == 'x' || field.code_ == 'X' || field.code_ == 'p';
    unsigned   radix     = hex ? 16 : field.code_ == 'o' ? 8 : 10;
    bool       matched   = false;
    if (remaining && (automatic || hex) && input.Peek() == '0') {
        input.Consume();
        --remaining;
        if (remaining && (input.Peek() == 'x' || input.Peek() == 'X')) {
            input.Consume();
            --remaining;
            radix = 16;
        } else {
            matched = true;
            if (automatic) {
                radix = 8;
            }
        }
    }

    uintmax_t value = 0;
    while (remaining) {
        const unsigned digit = Digit(input.Peek());
        if (digit >= radix) {
            break;
        }
        value   = value * radix + digit;
        matched = true;
        input.Consume();
        --remaining;
    }
    if (!matched) {
        return ScanResult::MISMATCH;
    }
    StoreInteger(arguments, field, negative ? 0 - value : value);
    return ScanResult::MATCH;
}

/**
 * @brief Grows a partial allocation without publishing it or losing it on failure.
 * @param input Owner until the complete conversion commits.
 * @param capacity Current number of elements, updated only on success.
 * @param needed Required elements including any terminator.
 * @return True when the array has enough space for this step.
 */
template <typename Character>
[[nodiscard]] bool Reserve(ScanInput& input, size_t& capacity, size_t needed) noexcept {
    if (needed <= capacity) {
        return true;
    }

    constexpr size_t kMaximum = SIZE_MAX / sizeof(Character);
    if (needed > kMaximum) {
        return false;
    }
    const size_t target = capacity == 0 ? 16 : capacity > kMaximum / 2 ? kMaximum : capacity * 2;
    void*        block  = realloc(input.pending_, target * sizeof(Character));
    if (!block) {
        return false;
    }
    input.pending_ = block;
    capacity       = target;
    return true;
}

/**
 * @brief Matches byte arrays, words and scansets, including allocated destinations.
 * @param input Cursor with the first candidate byte available.
 * @param field Width and assignment policy for this conversion.
 * @param arguments Destination list, unused when assignment is suppressed.
 * @return Match, incompatible input or a storage or character conversion failure.
 */
template <typename Character>
[[nodiscard]] ScanResult
Text(ScanInput& input, const ScanField& field, va_list& arguments) noexcept {
    const bool terminated = field.code_ != 'c';
    const bool utf8       = sizeof(Character) > 1 && XOS::MiniOS::Detail::UsesUtf8();
    size_t     count      = 0;
    size_t     capacity   = 0;
    Character* output     = nullptr;
    if (!field.suppress_ && !field.allocate_) {
        output = va_arg(arguments, Character*);
    }

    while (count < field.width_) {
        const int byte = input.Peek();
        if (byte == EOF || (field.code_ == 's' && isspace(byte)) ||
            (field.code_ == '[' && !utf8 && !field.Contains(byte))) {
            break;
        }
        if (!field.suppress_) {
            if (field.allocate_) {
                if (count > SIZE_MAX - 1 - terminated ||
                    !Reserve<Character>(input, capacity, count + 1 + terminated)) {
                    return input.Fail(ENOMEM);
                }
                output = static_cast<Character*>(input.pending_);
            }
        }

        /*
         * The width counts decoded characters. The input cursor and %n
         * always count original bytes, including a split UTF-8 sequence.
         */
        uint32_t scalar = byte;
        if constexpr (sizeof(Character) > 1) {
#if MINIOS_MODULE_utf8
            unsigned char bytes[MB_LEN_MAX];
            size_t        size = 0;
#endif
            mbstate_t state{};
            int       current = byte;
            for (;;) {
#if MINIOS_MODULE_utf8
                bytes[size++] = static_cast<unsigned char>(current);
#endif
                const auto result = Feed(state, current, utf8, scalar);
                if (result == DecodeStatus::INVALID) {
                    return input.Fail(EILSEQ);
                }
                input.Consume();
                if (result == DecodeStatus::READY) {
                    break;
                }
                current = input.Peek();
                if (current == EOF) {
                    return input.Fail(EILSEQ);
                }
            }
#if MINIOS_MODULE_utf8
            if (utf8 && field.code_ == '[' && !field.ContainsWide(scalar)) {
                input.Reject(bytes, size);
                break;
            }
#endif
        } else {
            input.Consume();
        }
        if (!field.suppress_) {
            output[count] = static_cast<Character>(scalar);
        }
        ++count;
    }

    /*
     * A character array must fill its width. A word or scanset needs one
     * matching character and has a terminator outside the field width.
     */
    if (!count || (!terminated && count != field.width_)) {
        return ScanResult::MISMATCH;
    }
    if (output && terminated) {
        output[count] = 0;
    }
    if (output && field.allocate_) {
        *va_arg(arguments, Character**) = output;
        input.pending_                  = nullptr;
    }
    return ScanResult::MATCH;
}

/**
 * @brief Executes one directive without consuming beyond the allowed field.
 * @param input Call-local source and byte count.
 * @param field Parsed conversion specification.
 * @param arguments Cursor at the selected pointer or next sequential argument.
 * @return Directive status before updating the assignment count.
 */
[[nodiscard]] ScanResult
Convert(ScanInput& input, const ScanField& field, va_list& arguments) noexcept {
    if (field.code_ == 'n') {
        StoreInteger(arguments, field, input.count_);
        return ScanResult::MATCH;
    }
    if (field.code_ != 'c' && field.code_ != '[') {
        input.SkipSpace();
    }
    if (input.Peek() == EOF) {
        return ScanResult::FAILURE;
    }

    switch (field.code_) {
    case '%':
        if (input.Peek() != '%') {
            return ScanResult::MISMATCH;
        }
        input.Consume();
        return ScanResult::MATCH;
    case 'd':
    case 'i':
    case 'o':
    case 'u':
    case 'x':
    case 'X':
    case 'p': return Integer(input, field, arguments);
    case 's':
    case 'c':
    case '[':
        return field.length_ == 'l' ? Text<wchar_t>(input, field, arguments)
                                    : Text<char>(input, field, arguments);
    case 'a':
    case 'A':
    case 'e':
    case 'E':
    case 'f':
    case 'F':
    case 'g':
    case 'G':
#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_float_input
        return XOS::MiniOS::Detail::ScanFloat(input, field, arguments);
#else
        return input.Fail(ENOTSUP);
#endif
    default: return input.Fail(EINVAL);
    }
}

/**
 * @brief Interprets the format while tracking successful conversions and assignments separately.
 * @param input Call-local source with optional stream ownership.
 * @param format Format string, traversed once in directive order.
 * @param arguments Private copy of the caller's argument list.
 * @return Assignment count or EOF on an initial input failure.
 */
[[nodiscard]] int Scan(ScanInput& input, const char* format, va_list& arguments) noexcept {
    int  assignments = 0;
    bool converted   = false;
    while (*format) {
        if (isspace(static_cast<unsigned char>(*format))) {
            input.SkipSpace();
            ++format;
            continue;
        }
        if (*format != '%') {
            const int byte = input.Peek();
            if (byte != static_cast<unsigned char>(*format++)) {
                return byte == EOF && !converted ? EOF : assignments;
            }
            input.Consume();
            continue;
        }

        ScanField field{};
        ++format;
        if (!field.Parse(format)) {
            errno = EINVAL;
            return converted ? assignments : EOF;
        }

        ScanResult result;
        if (field.index_) {
            /*
             * Every preceding operand of a numbered input directive is an
             * object pointer on these ABIs. Seek on an independent list so
             * repeated indices reuse the original destination.
             */
            va_list selected;
            va_copy(selected, arguments);
            for (unsigned i = 1; i < field.index_; ++i) {
                static_cast<void>(va_arg(selected, void*));
            }
            result = Convert(input, field, selected);
            va_end(selected);
        } else {
            result = Convert(input, field, arguments);
        }
        if (result != ScanResult::MATCH) {
            return result == ScanResult::FAILURE && !converted ? EOF : assignments;
        }
        if (field.code_ != '%') {
            converted = true;
            if (!field.suppress_ && field.code_ != 'n') {
                ++assignments;
            }
        }
    }
    return assignments;
}

}  // namespace

/**
 * @brief Reads formatted fields from standard input.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int scanf(const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int result = vscanf(format, arguments);
    va_end(arguments);
    return result;
}

/**
 * @brief Reads formatted fields from standard input.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int vscanf(const char* format, va_list arguments) noexcept {
    return vfscanf(stdin, format, arguments);
}

/**
 * @brief Reads formatted fields from a locked byte stream.
 * @param stream Live readable stream.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int fscanf(FILE* stream, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int result = vfscanf(stream, format, arguments);
    va_end(arguments);
    return result;
}

/**
 * @brief Reads formatted fields from a locked byte stream.
 * @param stream Live readable stream.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int vfscanf(FILE* stream, const char* format, va_list arguments) noexcept {
    va_list copy;
    va_copy(copy, arguments);
    ScanInput input{stream, nullptr};
    flockfile(stream);
    MiniOSCleanup cleanup{ScanInput::Release, &input, nullptr};
    MiniOSPushCleanup(&cleanup);
    const int result = stream->BeginBytes() ? Scan(input, format, copy) : EOF;
    MiniOSPopCleanup(1);
    va_end(copy);
    return result;
}

/**
 * @brief Reads formatted fields from a byte string.
 * @param text Null-terminated input, retained by the caller.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int sscanf(const char* text, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int result = vsscanf(text, format, arguments);
    va_end(arguments);
    return result;
}

/**
 * @brief Reads formatted fields from a byte string.
 * @param text Null-terminated input, retained by the caller.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
extern "C" int vsscanf(const char* text, const char* format, va_list arguments) noexcept {
    va_list copy;
    va_copy(copy, arguments);
    ScanInput input{nullptr, text};
    const int result = Scan(input, format, copy);
    if (input.pending_) {
        ScanInput::Release(&input);
    }
    va_end(copy);
    return result;
}
