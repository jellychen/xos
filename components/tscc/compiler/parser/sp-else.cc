/**
 * @file sp-else.cc
 * @brief Else recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Else production.
 * @code
 * <Else> ::= "else" <Statement>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Else(Node* node) {
    if (Take(K::ELSE_KEYWORD)) {
        Add(node, Statement());
    }
}

}
