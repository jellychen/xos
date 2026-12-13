/**
 * @file sp-optional-catch.cc
 * @brief OptionalCatch recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalCatch production.
 * @code
 * <OptionalCatch> ::= <CatchClause>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalCatch(Node* node) {
    if (At(K::CATCH_KEYWORD)) {
        Add(node, CatchClause());
    }
}

}
