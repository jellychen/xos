/**
 * @file sp-jsx-name.cc
 * @brief JsxName recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxName production.
 * @code
 * <JsxName> ::= <Identifier>
 *     | <JsxNamespacedName>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxName() {
    if (Peek().kind_ < K::IDENTIFIER) {
        return Missing(1003);
    }
    if (Peek(1).kind_ == K::COLON_TOKEN) {
        return JsxNamespacedName();
    }
    auto* name = At(K::THIS_KEYWORD) ? Leaf() : Name();
    while (At(K::MINUS_TOKEN) && Peek().byte_ == name->last_ && Peek(1).kind_ >= K::IDENTIFIER) {
        index_ += 2;
        Finish(name);
        name->text_ = View(name->text_.data(), name->last_ - name->first_);
    }
    auto checkName = [this](Node* word) {
        if (word->text_.find('\\') != View::npos) {
            errors_.push_back({17021, word->start_, word->end_, word->first_});
            word->flags_ |= Flags::kNodeError;
        }
    };
    checkName(name);
    while (At(K::DOT_TOKEN)) {
        if (Peek(1).kind_ == K::PRIVATE_IDENTIFIER) {
            auto* access = Wrap(K::PROPERTY_ACCESS_EXPRESSION, name);
            index_ += 2;
            auto* missing = Finish(Begin(K::IDENTIFIER));
            missing->flags_ |= Flags::kNodeError;
            errors_.push_back(
                {1003,
                 missing->pos_,
                 missing->pos_,
                 tokens_[index_ - 1].byte_ + tokens_[index_ - 1].text_.size()});
            Add(access, missing);
            return Finish(access);
        }
        name = PropertyAccessExpression(name);
        checkName(name->Children().back());
    }
    return name;
}

}
