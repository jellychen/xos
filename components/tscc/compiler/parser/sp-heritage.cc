/**
 * @file sp-heritage.cc
 * @brief Heritage recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Heritage production.
 * @code
 * <Heritage> ::= <HeritageClause> <Heritage>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Heritage(Node* node) {
    while (At(K::EXTENDS_KEYWORD) || At(K::IMPLEMENTS_KEYWORD)) {
        Add(node, HeritageClause());
    }
}

}
