/**
 * @file sp-optional-attributes.cc
 * @brief OptionalAttributes recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalAttributes production.
 * @code
 * <OptionalAttributes> ::= <ImportAttributes>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalAttributes(Node* node) {
    if (At(K::WITH_KEYWORD) || At(K::ASSERT_KEYWORD)) {
        Add(node, ImportAttributes());
    }
}

}
