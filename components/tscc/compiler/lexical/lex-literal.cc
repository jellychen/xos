/**
 * @file lex-literal.cc
 * @brief Number, string, template and regular expression productions.
 */

#include "lex-cursor.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Consume one digit sequence including separators for numeric recovery.
 * @param base Radix selected by the literal prefix.
 */
void Cursor::Digits(unsigned base) noexcept {
    while (!Done()) {
        /*
         * A non-digit starts the exponent, suffix or next token.
         */
        const auto byte = Peek();
        if (byte != '_' && !(byte >= '0' && byte <= '9' && unsigned(byte - '0') < base) &&
            !(base == 16 && ((byte >= 'a' && byte <= 'f') || (byte >= 'A' && byte <= 'F')))) {
            break;
        }
        ++offset_;
    }
}

/**
 * @brief Recognize a number, keeping fractional and exponent forms out of BigInt.
 * @return Numeric or bigint literal kind.
 */
Kind Cursor::Number() noexcept {
    /*
     * Only the decimal production accepts fractional digits and an exponent.
     */
    bool integer = true;
    if (Peek() == '0' && (Peek(1) == 'x' || Peek(1) == 'X')) {
        offset_ += 2;
        Digits(16);
    } else if (Peek() == '0' && (Peek(1) == 'b' || Peek(1) == 'B')) {
        offset_ += 2;
        Digits(2);
    } else if (Peek() == '0' && (Peek(1) == 'o' || Peek(1) == 'O')) {
        offset_ += 2;
        Digits(8);
    } else {
        /*
         * A legacy octal stops before the decimal point or exponent. A digit
         * outside the octal range selects the decimal production instead.
         */
        if (Peek() == '0' && Peek(1) >= '0' && Peek(1) <= '7') {
            while (Peek() >= '0' && Peek() <= '7') {
                ++offset_;
            }
            if (Peek() != '8' && Peek() != '9') {
                return Kind::NUMERIC_LITERAL;
            }
        }
        Digits(10);
        if (Take('.')) {
            integer = false;
            Digits(10);
        }

        if (Take('e') || Take('E')) {
            integer = false;
            if (!Take('+')) {
                Take('-');
            }
            Digits(10);
        }
    }

    return Take('n') && integer ? Kind::BIG_INT_LITERAL : Kind::NUMERIC_LITERAL;
}

/**
 * @brief Consume a quoted string without interpreting its value.
 * @param attribute Whether the quote delimits a JSX attribute.
 * @return StringLiteral including its source delimiters and escapes.
 */
Kind Cursor::String(bool attribute) noexcept {
    /*
     * Only an unescaped matching quote closes the literal. A continuation may span CRLF.
     */
    const char quote = source_[offset_++];
    while (!Done() && (attribute || (Peek() != '\r' && Peek() != '\n'))) {
        if (Take(quote)) {
            return Kind::STRING_LITERAL;
        }

        if (!attribute && Take('\\')) {
            if (Take('\r')) {
                Take('\n');
                continue;
            }
            if (Done()) {
                break;
            }
        }
        ++offset_;
    }
    unterminated_ = true;
    return Kind::STRING_LITERAL;
}

/**
 * @brief Consume the text between a template delimiter and the next substitution or end.
 * @return Fragment kind determined by both the opening and closing delimiters.
 */
Kind Cursor::Template() noexcept {
    /*
     * A continuation starts at the closing brace of an embedded expression.
     */
    const bool head = source_[offset_++] == '`';
    while (!Done()) {
        if (Take('`')) {
            break;
        }
        if (Peek() == '$' && Peek(1) == '{') {
            offset_ += 2;
            return head ? Kind::TEMPLATE_HEAD : Kind::TEMPLATE_MIDDLE;
        }
        if (Take('\\') && Done()) {
            break;
        }
        ++offset_;
    }
    return head ? Kind::NO_SUBSTITUTION_TEMPLATE_LITERAL : Kind::TEMPLATE_TAIL;
}

/**
 * @brief Scan regular expression text without terminating at slashes in character classes.
 * @return RegExp token including identifier-part flags.
 */
Kind Cursor::RegExp() noexcept {
    ++offset_;

    /*
     * Ignore escaped brackets and delimiters when tracking the character class.
     */
    const auto body    = offset_;
    bool       inClass = false;
    while (!Done() && !Line()) {
        if (Take('\\')) {
            if (!Done() && !Line()) {
                ++offset_;
            }
            continue;
        }

        if (!inClass && Take('/')) {
            /*
             * Flags follow the IdentifierPart production. Their validity is checked separately.
             */
            char32_t scalar = 0;
            while (IdentifierPart(false, scalar)) {
            }
            return Kind::REGULAR_EXPRESSION_LITERAL;
        }

        if (Peek() == '[') {
            inClass = true;
        } else if (Peek() == ']') {
            inClass = false;
        }
        ++offset_;
    }
    /*
     * Only rescan on failure. Leave unmatched enclosing delimiters and the
     * statement terminator for the expression parser.
     */
    unterminated_     = true;
    const auto limit  = offset_;
    offset_           = body;
    inClass           = false;
    size_t groups     = 0;
    bool   quantifier = false;
    while (offset_ < limit) {
        const auto ch = Peek();
        ++offset_;
        if (ch == '\\' && offset_ < limit) {
            ++offset_;
        } else if (inClass) {
            inClass = ch != ']';
        } else if (ch == '[') {
            inClass = true;
        } else if (ch == '(') {
            ++groups;
        } else if (ch == ')' && groups) {
            --groups;
        } else if (ch == '{') {
            quantifier = true;
        } else if (ch == '}' && quantifier) {
            quantifier = false;
        } else if (ch == ')' || ch == ']' || ch == '}') {
            --offset_;
            break;
        }
    }
    while (offset_ > body) {
        const auto ch = source_[offset_ - 1];
        if (ch != ';' && ch != ' ' && ch != '\t') {
            break;
        }
        --offset_;
    }
    return Kind::REGULAR_EXPRESSION_LITERAL;
}

}
