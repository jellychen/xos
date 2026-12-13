/**
 * @file sp-check-token.cc
 * @brief Associate scanning errors with the affected syntax nodes.
 */

#include "sp-parser.h"
#include "../lexical/lex-cursor.h"

namespace XOS::TSCC {

/**
 * @brief Check the spelling of a literal at most once per token.
 * @return True for an invalid token.
 */
bool Parser::CheckToken() {
    if (checked_ == index_) {
        return malformed_;
    }
    checked_           = index_;
    const auto& token  = Peek();
    const auto  before = errors_.size();
    if (token.conflict_ && !source_.empty()) {
        Detail::Cursor cursor(source_);
        cursor.offset_ = index_ ? tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size() : 0;
        auto position  = token.pos_;
        while (cursor.offset_ < token.byte_) {
            if (cursor.ConflictStart()) {
                errors_.push_back({1185, position, position + 7, cursor.offset_});
            }
            size_t width = 0;
            position += cursor.Scalar(width) > 0xffff ? 2 : 1;
            cursor.offset_ += width;
        }
    }
    if (token.unterminated_ && !At(K::STRING_LITERAL)) {
        if (At(K::REGULAR_EXPRESSION_LITERAL)) {
            errors_.push_back({1161, token.start_, token.end_, token.byte_});
        } else {
            errors_.push_back(
                {At(K::END_OF_FILE) ? 1010 : 1002,
                 token.end_,
                 token.end_,
                 token.byte_ + token.text_.size()});
        }
    }
    switch (token.kind_) {
    case K::NUMERIC_LITERAL:
    case K::BIG_INT_LITERAL: CheckNumber(token); break;
    case K::STRING_LITERAL:
        CheckEscapes(token);
        if (token.unterminated_ && (errors_.empty() || errors_.back().start_ != token.end_)) {
            const auto end = token.byte_ + token.text_.size();
            if (token.text_.ends_with('\\')) {
                errors_.push_back({1126, token.end_, token.end_, end});
            } else {
                errors_.push_back({1002, token.end_, token.end_, end});
            }
        }
        break;
    case K::NO_SUBSTITUTION_TEMPLATE_LITERAL:
    case K::TEMPLATE_TAIL:                    {
        size_t delimiter = token.text_.size();
        while (delimiter > 1 && token.text_[delimiter - 2] == '\\') {
            --delimiter;
        }
        if (token.text_.size() < 2 || token.text_.back() != '`' ||
            (token.text_.size() - delimiter) % 2) {
            errors_.push_back({1160, token.end_, token.end_, token.byte_ + token.text_.size()});
        }
        break;
    }
    case K::PRIVATE_IDENTIFIER:
        if (token.text_.size() == 1 && !(jsx_ && index_ &&
                                         (tokens_[index_ - 1].kind_ == K::GREATER_THAN_TOKEN ||
                                          tokens_[index_ - 1].kind_ == K::CLOSE_BRACE_TOKEN))) {
            errors_.push_back({1127, token.start_, token.end_, token.byte_});
        }
        break;
    case K::HASH_TOKEN:
        if (Peek(1).kind_ == K::EXCLAMATION_TOKEN && token.end_ == Peek(1).start_) {
            errors_.push_back({18026, token.start_, Peek(1).end_, token.byte_});
        }
        break;
    case K::UNKNOWN:
        if (jsx_ && index_ && tokens_[index_ - 1].kind_ == K::GREATER_THAN_TOKEN) {
            break;
        }
        errors_.push_back({1127, token.start_, token.end_, token.byte_});
        break;
    default: break;
    }
    malformed_ = before != errors_.size();
    return malformed_;
}

/**
 * @brief An error from scanning lookahead is visible before the previous node closes.
 * @param node Node completed at this boundary.
 * @return Completed node.
 */
Node* Parser::Complete(Node* node) {
    if (checked_ != index_ && CheckToken()) {
        pending_error_ = true;
    }
    if (pending_error_) {
        node->flags_ |= Flags::kNodeError;
        pending_error_ = false;
    }
    return node;
}

}
