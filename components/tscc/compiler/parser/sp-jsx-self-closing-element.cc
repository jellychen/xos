/**
 * @file sp-jsx-self-closing-element.cc
 * @brief JsxSelfClosingElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The name and attributes are attached. Consume the slash and closing angle.
 * @code
 * <JsxSelfClosingElement> ::= "<" <JsxName> <TypeArguments> <JsxAttributes> "/" ">"
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::JsxSelfClosingElement(Node* node) {
    arena_.Resolve(node, K::JSX_SELF_CLOSING_ELEMENT);
    Expect(K::SLASH_TOKEN);
    Expect(K::GREATER_THAN_TOKEN);
    return Finish(node);
}

}
