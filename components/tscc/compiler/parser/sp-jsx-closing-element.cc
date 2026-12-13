/**
 * @file sp-jsx-closing-element.cc
 * @brief JsxClosingElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxClosingElement production.
 * @code
 * <JsxClosingElement> ::= "</" <JsxName> ">"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxClosingElement() {
    auto* node = Begin(K::JSX_CLOSING_ELEMENT);
    node->pos_ = node->start_;
    Expect(K::LESS_THAN_SLASH_TOKEN);
    Add(node, JsxName());
    Expect(K::GREATER_THAN_TOKEN);
    return Finish(node);
}

}
