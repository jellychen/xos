/**
 * @file sp-jsx-namespaced-name.cc
 * @brief JsxNamespacedName recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxNamespacedName production.
 * @code
 * <JsxNamespacedName> ::= <Identifier> ":" <Identifier>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxNamespacedName() {
    auto* node = Begin(K::JSX_NAMESPACED_NAME);
    Add(node, Name());
    Expect(K::COLON_TOKEN);
    Add(node, Name());
    return Finish(node);
}

}
