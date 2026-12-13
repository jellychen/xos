/**
 * @file sp-jsx-child.cc
 * @brief JsxChild recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxChild production.
 * @code
 * <JsxChild> ::= <JsxText>
 *     | <JsxExpression>
 *     | <Jsx>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxChild() {
    if (At(K::OPEN_BRACE_TOKEN)) {
        auto* embedded = JsxExpression();
        embedded->pos_ = embedded->start_;
        return embedded;
    }
    if (At(K::LESS_THAN_TOKEN)) {
        auto* child = Jsx();
        child->pos_ = child->start_;
        if (child->kind_ == K::JSX_ELEMENT || child->kind_ == K::JSX_FRAGMENT) {
            child->Children().front()->pos_ = child->start_;
        }
        return child;
    }

    auto*      text  = Begin(K::JSX_TEXT);
    const auto first = index_;
    while (!At(K::END_OF_FILE) && !At(K::LESS_THAN_TOKEN) && !At(K::LESS_THAN_SLASH_TOKEN) &&
           !At(K::OPEN_BRACE_TOKEN)) {
        if (At(K::GREATER_THAN_TOKEN) || At(K::CLOSE_BRACE_TOKEN)) {
            Error(At(K::GREATER_THAN_TOKEN) ? 1382 : 1381);
            text->flags_ |= Flags::kNodeError;
            pending_error_ = false;
        }
        if (At(K::EQUALS_GREATER_THAN_TOKEN)) {
            errors_.push_back({1382, Peek().end_ - 1, Peek().end_, Peek().byte_ + 1});
            text->flags_ |= Flags::kNodeError;
        }
        ++index_;
    }
    /*
     * A closing brace can end an attribute expression. The JSX scanner
     * rescans the text when the following delimiter belongs to a nested tag.
     */
    if (first && tokens_[first - 1].kind_ == K::CLOSE_BRACE_TOKEN &&
        tokens_[first].kind_ == K::CLOSE_BRACE_TOKEN &&
        (At(K::LESS_THAN_SLASH_TOKEN) || At(K::OPEN_BRACE_TOKEN))) {
        for (auto i = first; i < index_; ++i) {
            const auto& token = tokens_[i];
            if ((token.kind_ == K::GREATER_THAN_TOKEN || token.kind_ == K::CLOSE_BRACE_TOKEN) &&
                (errors_.empty() || errors_.back().start_ != token.start_)) {
                errors_.push_back(
                    {token.kind_ == K::GREATER_THAN_TOKEN ? 1382 : 1381,
                     token.start_,
                     token.end_,
                     token.byte_});
            }
        }
    }
    text->first_ = tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size();
    text->end_   = Peek().start_;
    text->limit_ = text->last_ = Peek().byte_;
    return text;
}

}
