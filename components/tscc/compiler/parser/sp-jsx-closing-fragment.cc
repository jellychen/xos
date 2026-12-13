/**
 * @file sp-jsx-closing-fragment.cc
 * @brief JsxClosingFragment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxClosingFragment production.
 * @code
 * <JsxClosingFragment> ::= "</" ">"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxClosingFragment() {
    auto* node = Begin(K::JSX_CLOSING_FRAGMENT);
    node->pos_ = node->start_;
    Expect(K::LESS_THAN_SLASH_TOKEN);
    if (!Take(K::GREATER_THAN_TOKEN)) {
        Error(17015);
    }
    return Finish(node);
}

}
