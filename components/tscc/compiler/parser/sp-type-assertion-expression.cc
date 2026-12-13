/**
 * @file sp-type-assertion-expression.cc
 * @brief TypeAssertionExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeAssertionExpression production.
 * @code
 * <TypeAssertionExpression> ::= "<" <Type> ">" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeAssertionExpression() {
    auto* node = Begin(K::TYPE_ASSERTION_EXPRESSION);
    ++index_;
    Add(node, Type());
    Expect(K::GREATER_THAN_TOKEN);
    Add(node,
        At(K::YIELD_KEYWORD) && (flags_ & Flags::kYieldContext) ? Missing(1109) : UnaryOperand());
    return Finish(node);
}

}
