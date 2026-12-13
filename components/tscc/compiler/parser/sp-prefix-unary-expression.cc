/**
 * @file sp-prefix-unary-expression.cc
 * @brief PrefixUnaryExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the PrefixUnaryExpression production.
 * @code
 * <PrefixUnaryExpression> ::= <UnaryOperator> <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::PrefixUnaryExpression() {
    auto* node        = Begin(K::PREFIX_UNARY_EXPRESSION);
    node->text_       = Peek().text_;
    const bool update = At(K::PLUS_PLUS_TOKEN) || At(K::MINUS_MINUS_TOKEN);
    ++index_;
    if (!update && jsx_ && At(K::LESS_THAN_TOKEN)) {
        Add(node, Jsx());
    } else if (!update) {
        Add(node, UnaryOperand());
    } else if (
        UnaryOperator() || At(K::DELETE_KEYWORD) || At(K::TYPE_OF_KEYWORD) || At(K::VOID_KEYWORD) ||
        (At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext))) {
        Add(node, Missing(1109));
    } else {
        Add(node, ExpressionSuffix(Primary(), false));
    }
    return Finish(node);
}

}
