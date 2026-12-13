/**
 * @file sp-optional-await.cc
 * @brief OptionalAwait recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalAwait production.
 * @code
 * <OptionalAwait> ::= "await"
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalAwait(Node* node) {
    if (At(K::AWAIT_KEYWORD)) {
        Add(node, Leaf());
    }
}

}
