/**
 * @file sp-type-arguments.cc
 * @brief TypeArguments recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeArguments production.
 * @code
 * <TypeArguments> ::= "<" <Types> ">"
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::TypeArguments(Node* node) {
    if (Take(K::LESS_THAN_TOKEN)) {
        Types(node);
        if (At(K::UNKNOWN)) {
            Error(1005);
        } else {
            Expect(K::GREATER_THAN_TOKEN);
        }
    }
}

}
