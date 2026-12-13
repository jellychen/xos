/**
 * @file sp-optional-expression.cc
 * @brief OptionalExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The caller supplies the delimiter that makes this expression optional.
 * @code
 * <OptionalExpression> ::= <Expression>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 * @param stop Terminator of the optional expression.
 */
void Parser::OptionalExpression(Node* node, K stop) {
    if (!At(stop) && !At(K::END_OF_FILE) && !At(K::CLOSE_BRACE_TOKEN)) {
        Add(node, Expression());
    }
}

}
