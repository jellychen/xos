/**
 * @file sp-doc-type.cc
 * @brief Reparse braced JSDoc types with source-relative token coordinates.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"
#include "../lexical/lex-scanner.h"

namespace XOS::TSCC {

/**
 * @brief Read the final component of a tag name.
 * @param text Nonempty source-backed spelling.
 * @return Detached identifier.
 */
Node* Documentation::Name(std::string_view text) {
    text.remove_prefix(text.rfind('.') + 1);
    const auto start = static_cast<size_t>(text.data() - source_.data());
    auto*      name  = Make(Kind::IDENTIFIER, start, start + text.size());
    name->flags_ |= Flags::kJsDoc;
    name->text_ = text;
    return name;
}

/**
 * @brief Rebase the scanned tokens to the containing JavaScript source.
 * @param text Source slice inside a comment.
 * @return Temporary tokens, including EOF.
 */
std::pmr::vector<Token> Documentation::Tokens(std::string_view text) {
    std::pmr::vector<Token> tokens(&pool_);
    Scan(text, tokens);
    const auto byte     = static_cast<size_t>(text.data() - source_.data());
    const auto pos      = Position(byte);
    size_t     count    = 0;
    size_t     previous = 0;

    /*
     * A JSDoc wildcard followed by an optional marker and consecutive
     * nullable prefixes must not be scanned as JavaScript operators.
     */
    auto extraWidth = [](Kind kind) -> size_t {
        switch (kind) {
        case Kind::QUESTION_QUESTION_EQUALS_TOKEN: return 2;
        case Kind::QUESTION_QUESTION_TOKEN:
        case Kind::EXCLAMATION_EQUALS_TOKEN:
        case Kind::ASTERISK_EQUALS_TOKEN:          return 1;
        default:                                   return 0;
        }
    };
    size_t extra = 0;
    for (const auto& token : tokens) {
        extra += extraWidth(token.kind_);
    }

    /*
     * Grow once and expand backwards. Unread tokens stay valid and no
     * suffix has to be shifted repeatedly for long nullable annotations.
     */
    if (extra) {
        auto read = tokens.size();
        tokens.resize(read + extra);
        auto write = tokens.size();
        while (read && write > read) {
            const auto token = tokens[--read];
            auto       width = extraWidth(token.kind_);
            if (!width) {
                tokens[--write] = token;
                continue;
            }
            for (size_t j = width + 1; j > 0; --j) {
                auto& piece = tokens[--write];
                piece       = token;
                piece.text_ = token.text_.substr(j - 1, 1);
                piece.start_ += j - 1;
                piece.end_ = piece.start_ + 1;
                piece.byte_ += j - 1;
                piece.newline_ = token.newline_ && j == 1;
                switch (piece.text_.front()) {
                case '?': piece.kind_ = Kind::QUESTION_TOKEN; break;
                case '!': piece.kind_ = Kind::EXCLAMATION_TOKEN; break;
                case '*': piece.kind_ = Kind::ASTERISK_TOKEN; break;
                default:  piece.kind_ = Kind::EQUALS_TOKEN; break;
                }
            }
        }
    }

    size_t margin = text.npos;
    for (auto& token : tokens) {
        /*
         * Skip the leading star on continuation lines, preserving its width as trivia.
         */
        if (token.kind_ == Kind::ASTERISK_TOKEN && token.newline_) {
            margin = token.start_;
            continue;
        }
        token.doc_margin_ = margin != text.npos;
        if (token.doc_margin_ && token.kind_ == Kind::ASTERISK_TOKEN && count) {
            token.start_ = margin;
        }
        token.newline_ |= token.doc_margin_;
        margin     = text.npos;
        token.pos_ = previous;
        previous   = token.end_;
        token.byte_ += byte;
        token.pos_ += pos;
        token.start_ += pos;
        token.end_ += pos;
        tokens[count++] = token;
    }

    tokens.resize(count);
    return tokens;
}

/**
 * @brief Parse a tag annotation using the enclosing arena and a temporary token list.
 * @param text Type between the tag's braces.
 * @return Parsed type or null for an absent annotation.
 */
Node* Documentation::Type(std::string_view text) {
    if (text.empty()) {
        return nullptr;
    }
    auto tokens = Tokens(text);

    /*
     * Documentation diagnostics are separate from file syntax diagnostics.
     */
    std::pmr::vector<Diagnostic> diagnostics(&pool_);
    Parser                       nested(tokens, parser_.arena_, diagnostics);
    nested.flags_ = Flags::kJavaScriptFile | Flags::kJsDoc;
    auto* type    = nested.Type();
    if (nested.At(Kind::EQUALS_TOKEN)) {
        type = nested.JSDocOptionalType(type);
    }
    parser_.source_flags_ |= nested.source_flags_;
    if (type->kind_ == Kind::JSDOC_VARIADIC_TYPE) {
        type->flags_ |= parser_.flags_ & Flags::kAwaitContext;
    }
    type->flags_ |= Flags::kReparsed;
    return type;
}

}
