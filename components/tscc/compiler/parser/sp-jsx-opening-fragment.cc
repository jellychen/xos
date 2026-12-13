/**
 * @file sp-jsx-opening-fragment.cc
 * @brief JsxOpeningFragment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxOpeningFragment production.
 * @code
 * <JsxOpeningFragment> ::= "<" ">"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxOpeningFragment() {
    auto* node = Begin(K::JSX_OPENING_FRAGMENT);
    Expect(K::LESS_THAN_TOKEN);
    Expect(K::GREATER_THAN_TOKEN);
    return Finish(node);
}

}
