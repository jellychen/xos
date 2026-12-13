/**
 * @file sp-jsx-expression.cc
 * @brief JsxExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxExpression production.
 * @code
 * <JsxExpression> ::= "{" <OptionalExpression> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxExpression() {
    auto* node = Begin(K::JSX_EXPRESSION);
    Expect(K::OPEN_BRACE_TOKEN);
    Rest(node);
    OptionalExpression(node, K::CLOSE_BRACE_TOKEN);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
