/**
 * @file sp-type-parameters.cc
 * @brief TypeParameters recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeParameters production.
 * @code
 * <TypeParameters> ::= "<" <ParameterTypes> ">"
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::TypeParameters(Node* node) {
    if (Take(K::LESS_THAN_TOKEN)) {
        ParameterTypes(node);
        Expect(K::GREATER_THAN_TOKEN);
    }
}

}
