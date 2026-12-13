/**
 * @file sp-array-literal-expression.cc
 * @brief ArrayLiteralExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ArrayLiteralExpression production.
 * @code
 * <ArrayLiteralExpression> ::= "[" <Elements> "]"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ArrayLiteralExpression() {
    auto* node = Begin(K::ARRAY_LITERAL_EXPRESSION);
    ++index_;
    Elements(node, K::CLOSE_BRACKET_TOKEN);
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
