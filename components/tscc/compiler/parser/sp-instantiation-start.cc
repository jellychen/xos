/**
 * @file sp-instantiation-start.cc
 * @brief Type argument lookahead for expression suffixes.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Check whether an angle pair can precede an expression boundary.
 * @return Following token, or Unknown when the angles are relational operators.
 */
Kind Parser::InstantiationStart() const {
    if ((flags_ & Flags::kJavaScriptFile) || Peek(1).kind_ == K::COLON_TOKEN) {
        return K::UNKNOWN;
    }
    size_t depth   = 1;
    size_t nesting = 0;
    for (size_t i = index_ + 1; i + 1 < tokens_.size(); ++i) {
        const auto kind = tokens_[i].kind_;
        if (kind == K::UNKNOWN) {
            return K::UNKNOWN;
        }
        if (kind == K::OPEN_PAREN_TOKEN || kind == K::OPEN_BRACE_TOKEN ||
            kind == K::OPEN_BRACKET_TOKEN) {
            ++nesting;
        } else if (
            kind == K::CLOSE_PAREN_TOKEN || kind == K::CLOSE_BRACE_TOKEN ||
            kind == K::CLOSE_BRACKET_TOKEN) {
            if (!nesting) {
                return K::UNKNOWN;
            }
            --nesting;
        } else if (kind == K::LESS_THAN_TOKEN) {
            ++depth;
        } else if (kind == K::GREATER_THAN_TOKEN && !--depth) {
            if (tokens_[i + 1].newline_ && tokens_[i + 1].kind_ >= K::IDENTIFIER) {
                return tokens_[i + 1].kind_;
            }
            switch (tokens_[i + 1].kind_) {
            case K::BAR_BAR_TOKEN:
            case K::AMPERSAND_AMPERSAND_TOKEN:
            case K::QUESTION_QUESTION_TOKEN:
            case K::TEMPLATE_HEAD:
            case K::NO_SUBSTITUTION_TEMPLATE_LITERAL:
            case K::OPEN_PAREN_TOKEN:
            case K::SEMICOLON_TOKEN:
            case K::COMMA_TOKEN:
            case K::CLOSE_PAREN_TOKEN:
            case K::CLOSE_BRACKET_TOKEN:
            case K::CLOSE_BRACE_TOKEN:
            case K::DOT_TOKEN:
            case K::QUESTION_DOT_TOKEN:
            case K::QUESTION_TOKEN:
            case K::COLON_TOKEN:
            case K::END_OF_FILE:
            case K::INSTANCE_OF_KEYWORD:
            case K::AS_KEYWORD:
            case K::SATISFIES_KEYWORD:                return tokens_[i + 1].kind_;
            case K::EQUALS_TOKEN:
                return tokens_[i].end_ < tokens_[i + 1].start_ ? K::EQUALS_TOKEN : K::UNKNOWN;
            default: return K::UNKNOWN;
            }
        } else if (
            !nesting && (kind == K::SEMICOLON_TOKEN || kind == K::BAR_BAR_TOKEN ||
                         kind == K::AMPERSAND_AMPERSAND_TOKEN)) {
            return K::UNKNOWN;
        }
    }
    return K::UNKNOWN;
}

}
