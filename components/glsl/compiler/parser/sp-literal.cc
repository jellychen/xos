/**
 * @file sp-literal.cc
 * @brief Decodes literal values with locale-independent conversion and arena-backed payloads.
 */

#include "sp-state.h"
#include <charconv>
#include <limits>

namespace GLSL {

namespace {

using K = LexTokenKind;
using B = IrBasicType;

/**
 * @brief Removes the type-specific suffix without reading past the original token.
 * @param text Complete lexical spelling.
 * @param kind Literal kind assigned by the lexer.
 * @return Numeric portion with any suffix removed.
 */
std::string_view Digits(std::string_view text, K kind) noexcept {
    const auto suffix = [&] {
        switch (kind) {
        case K::UNSIGNED_INTEGER_LITERAL:
        case K::INTEGER_16_LITERAL:
        case K::INTEGER_64_LITERAL:          return 1u;
        case K::DOUBLE_LITERAL:
        case K::FLOAT_16_LITERAL:
        case K::UNSIGNED_INTEGER_16_LITERAL: return 2u;
        case K::UNSIGNED_INTEGER_64_LITERAL:
            return text.size() >= 3 &&
                           (text[text.size() - 3] == 'u' || text[text.size() - 3] == 'U')
                       ? 3u
                       : 2u;
        case K::FLOAT_LITERAL:
            return !text.empty() && (text.back() == 'f' || text.back() == 'F') ? 1u : 0u;
        default: return 0u;
        }
    }();

    return text.substr(0, text.size() >= suffix ? text.size() - suffix : 0);
}

/**
 * @brief Decodes one hexadecimal digit for extension string escapes.
 * @param ch Candidate byte.
 * @return Digit value, or -1 for a nondigit.
 */
int HexDigit(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }

    const auto lower = ch | 32;
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

/**
 * @brief Decodes an already validated escape sequence in a quoted GLSL token.
 * @param text Quoted payload, without opening and closing quotes.
 * @param cursor Index of the first byte after the backslash, advanced past the escape.
 * @return Decoded byte.
 */
char Escape(std::string_view text, std::size_t& cursor) noexcept {
    const char code = text[cursor++];
    switch (code) {
    case 'a': return '\a';
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'v': return '\v';
    case 'x': {
        unsigned value = 0;
        for (int digit; cursor < text.size() && (digit = HexDigit(text[cursor])) >= 0; ++cursor) {
            value = value * 16 + static_cast<unsigned>(digit);
        }

        return static_cast<char>(value);
    }
    default:
        if (code < '0' || code > '7') {
            return code;
        }

        unsigned value = static_cast<unsigned>(code - '0');
        for (int i = 0; i < 2 && cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '7';
             ++i) {
            value = value * 8 + static_cast<unsigned>(text[cursor++] - '0');
        }

        return static_cast<char>(value);
    }
}

}

/**
 * @brief Produces one typed source constant with shared arena storage for its scalar payload.
 * @return Constant node including its exact source range.
 */
IrTyped* ParserState::ParseLiteral() {
    const auto token  = current_;
    const auto kind   = token.Kind();
    const auto raw    = Text(token);
    auto       digits = Digits(raw, kind);
    IrConstant scalar;
    IrType     type;
    type.qualifier_.storage_ = IrStorageQualifier::EvqConst;

    if (kind == K::BOOLEAN_TRUE || kind == K::BOOLEAN_FALSE) {
        scalar           = IrConstant(kind == K::BOOLEAN_TRUE);
        type.basic_type_ = B::EbtBool;
    } else if (kind == K::STRING_LITERAL) {
        if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"') {
            Fail("Invalid string token spelling");
        }

        auto*      value   = arena_.Make<std::string>();
        const auto payload = raw.substr(1, raw.size() - 2);
        value->reserve(payload.size());
        for (std::size_t cursor = 0; cursor < payload.size();) {
            const char ch = payload[cursor++];
            if (ch == '\\' && cursor == payload.size()) {
                Fail("Incomplete string escape");
            }

            *value += ch == '\\' ? Escape(payload, cursor) : ch;
        }

        scalar           = IrConstant(value);
        type.basic_type_ = B::EbtString;
    } else if (LexCategory(kind) == LexTokenCategory::FLOAT_LITERAL) {
        double value = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (error == std::errc::result_out_of_range && end == digits.data() + digits.size()) {
            const auto exponent = digits.find_first_of("eE");
            const bool tiny =
                exponent != std::string_view::npos && digits.substr(exponent + 1, 1) == "-";
            value = tiny ? 0.0 : std::numeric_limits<double>::infinity();
        } else if (error != std::errc{} || end != digits.data() + digits.size()) {
            Fail("Invalid floating-point literal spelling");
        }

        type.basic_type_ = kind == K::DOUBLE_LITERAL     ? B::EbtDouble
                           : kind == K::FLOAT_16_LITERAL ? B::EbtFloat16
                                                         : B::EbtFloat;
        if (essl_ && type.basic_type_ != B::EbtDouble) {
            // The scanner delivers the magnitude. These powers give the pinned
            // frontend's exponent boundaries without decomposing each literal.
            const double minimum = type.basic_type_ == B::EbtFloat ? 0x1p-127 : 0x1p-15;
            const double maximum = type.basic_type_ == B::EbtFloat ? 0x1p127 : 0x1p15;
            if (value >= maximum) {
                value = std::numeric_limits<double>::infinity();
            } else if (value < minimum) {
                value = 0.0;
            }
        }
        scalar = IrConstant(value);
    } else {
        int radix = 10;
        if (digits.size() >= 2 && digits[0] == '0') {
            if (digits[1] == 'x' || digits[1] == 'X') {
                digits.remove_prefix(2);
                radix = 16;
            } else {
                radix = 8;
            }
        }

        unsigned long long value = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), value, radix);
        if (error != std::errc{} || end != digits.data() + digits.size()) {
            Fail("Invalid integer literal spelling");
        }

        switch (kind) {
        case K::INTEGER_16_LITERAL: scalar = IrConstant(static_cast<short>(value)); break;
        case K::UNSIGNED_INTEGER_16_LITERAL:
            scalar = IrConstant(static_cast<unsigned short>(value));
            break;
        case K::UNSIGNED_INTEGER_LITERAL:
            scalar = IrConstant(static_cast<unsigned int>(value));
            break;
        case K::INTEGER_64_LITERAL:          scalar = IrConstant(static_cast<long long>(value)); break;
        case K::UNSIGNED_INTEGER_64_LITERAL: scalar = IrConstant(value); break;
        default:                             scalar = IrConstant(static_cast<int>(value)); break;
        }
        type.basic_type_ = scalar.GetType();
    }

    Take();
    auto* result = arena_.MakeConstant(type, scalar);
    Locate(*result, token);
    result->literal_ = true;
    return result;
}

}
