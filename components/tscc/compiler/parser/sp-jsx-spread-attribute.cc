/**
 * @file sp-jsx-spread-attribute.cc
 * @brief JsxSpreadAttribute recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxSpreadAttribute production.
 * @code
 * <JsxSpreadAttribute> ::= "{" "..." <Expression> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxSpreadAttribute() {
    auto* node = Begin(K::JSX_SPREAD_ATTRIBUTE);
    ++index_;
    Expect(K::DOT_DOT_DOT_TOKEN);
    Add(node, Expression());
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
