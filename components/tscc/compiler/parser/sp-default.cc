/**
 * @file sp-default.cc
 * @brief Default recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Default production.
 * @code
 * <Default> ::= "=" <Assignment>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Default(Node* node) {
    if (Take(K::EQUALS_TOKEN)) {
        Add(node, Assignment());
    }
}

}
