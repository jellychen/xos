/**
 * @file sp-default-type.cc
 * @brief DefaultType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the DefaultType production.
 * @code
 * <DefaultType> ::= "=" <Type>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::DefaultType(Node* node) {
    if (Take(K::EQUALS_TOKEN)) {
        Add(node, Type());
    }
}

}
