/**
 * @file sp-optional-finally.cc
 * @brief OptionalFinally recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalFinally production.
 * @code
 * <OptionalFinally> ::= "finally" <Block>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalFinally(Node* node) {
    if (Take(K::FINALLY_KEYWORD)) {
        Add(node, Block());
    }
}

}
