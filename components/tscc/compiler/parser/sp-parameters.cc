/**
 * @file sp-parameters.cc
 * @brief Parameters recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Parameters production.
 * @code
 * <Parameters> ::= <Parameter>
 *     | <Parameter> "," <Parameters>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Parameters(Node* node) {
    if (!Take(K::OPEN_PAREN_TOKEN)) {
        Error(1005);
        return;
    }
    DelimitedList(node, List::PARAMETERS);
    Expect(K::CLOSE_PAREN_TOKEN);
}

}
