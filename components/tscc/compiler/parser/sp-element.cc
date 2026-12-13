/**
 * @file sp-element.cc
 * @brief Element recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Element production.
 * @code
 * <Element> ::= <Assignment>
 *     | <SpreadElement>
 *     | <OmittedExpression>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Element() {
    if (At(K::COMMA_TOKEN)) {
        return OmittedExpression();
    }
    return At(K::DOT_DOT_DOT_TOKEN) ? SpreadElement() : Assignment();
}

}
