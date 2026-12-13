/**
 * @file sp-rest.cc
 * @brief Rest recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Rest production.
 * @code
 * <Rest> ::= "..."
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Rest(Node* node) {
    if (At(K::DOT_DOT_DOT_TOKEN)) {
        Add(node, Leaf());
    }
}

}
