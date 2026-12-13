/**
 * @file sp-parenthesized-expression.cc
 * @brief ParenthesizedExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ParenthesizedExpression production.
 * @code
 * <ParenthesizedExpression> ::= "(" <Expression> ")"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ParenthesizedExpression() {
    auto*      node   = Begin(K::PARENTHESIZED_EXPRESSION);
    const auto before = index_;
    ++index_;
    const bool conditional = conditional_operand_;
    conditional_operand_   = false;
    const auto outer       = flags_;
    flags_ &= ~(Flags::kDisallowIn | Flags::kDecoratorContext);
    Add(node, Expression());
    flags_               = outer;
    conditional_operand_ = conditional;
    Expect(K::CLOSE_PAREN_TOKEN);
    Finish(node);
    if (tokens_[before].js_doc_ && (flags_ & Flags::kJavaScriptFile)) {
        return Documentation(*this, before).Cast(node);
    }
    return node;
}

}
