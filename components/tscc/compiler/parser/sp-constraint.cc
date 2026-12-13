/**
 * @file sp-constraint.cc
 * @brief Constraint recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Constraint production.
 * @code
 * <Constraint> ::= "extends" <Type>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Constraint(Node* node) {
    if (Take(K::EXTENDS_KEYWORD)) {
        Add(node, Type());
    }
}

}
