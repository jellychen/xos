/**
 * @file sp-object-literal-expression.cc
 * @brief ObjectLiteralExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ObjectLiteralExpression production.
 * @code
 * <ObjectLiteralExpression> ::= "{" <Properties> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ObjectLiteralExpression() {
    auto* node = Begin(K::OBJECT_LITERAL_EXPRESSION);
    ++index_;
    Properties(node);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
