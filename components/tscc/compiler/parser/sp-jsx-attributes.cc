/**
 * @file sp-jsx-attributes.cc
 * @brief JsxAttributes recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxAttributes production.
 * @code
 * <JsxAttributes> ::= <JsxAttribute> <JsxAttributes>
 *     | <JsxSpreadAttribute> <JsxAttributes>
 *     | ε
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxAttributes() {
    auto* node = Begin(K::JSX_ATTRIBUTES);
    if (At(K::SLASH_TOKEN) || At(K::GREATER_THAN_TOKEN)) {
        node->start_ = node->pos_;
        node->first_ = tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size();
    }
    while (!At(K::END_OF_FILE) && !At(K::SLASH_TOKEN) && !At(K::GREATER_THAN_TOKEN)) {
        if (Peek().kind_ < K::IDENTIFIER && !At(K::OPEN_BRACE_TOKEN)) {
            Error(1003);
            if (ExpressionStart() || At(K::LESS_THAN_SLASH_TOKEN)) {
                break;
            }
            ++index_;
            continue;
        }
        const auto before = index_;
        Add(node, At(K::OPEN_BRACE_TOKEN) ? JsxSpreadAttribute() : JsxAttribute());
        Progress(before);
        if (At(K::SEMICOLON_TOKEN) && !errors_.empty() && errors_.back().start_ == Peek().start_) {
            pending_error_ = true;
            break;
        }
    }
    return Finish(node);
}

}
