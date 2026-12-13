/**
 * @file sp-jsx-opening-element.cc
 * @brief JsxOpeningElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Leave the closing delimiter to Jsx so it can distinguish paired and self-closing tags.
 * @code
 * <JsxOpeningElement> ::= "<" <JsxName> <TypeArguments> <JsxAttributes> ">"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxOpeningElement() {
    auto* node = Begin(K::JSX_OPENING_ELEMENT);
    Expect(K::LESS_THAN_TOKEN);
    Add(node, JsxName());
    if (!(flags_ & Flags::kJavaScriptFile)) {
        TypeArguments(node);
    }
    Add(node, JsxAttributes());
    return Finish(node);
}

}
