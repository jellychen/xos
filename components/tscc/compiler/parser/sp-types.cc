/**
 * @file sp-types.cc
 * @brief Types recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Types production.
 * @code
 * <Types> ::= <Type>
 *     | <Type> "," <Types>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Types(Node* node) {
    while (!At(K::GREATER_THAN_TOKEN) && !At(K::END_OF_FILE)) {
        Add(node, Type());
        if (!Take(K::COMMA_TOKEN)) {
            break;
        }
    }
}

}
