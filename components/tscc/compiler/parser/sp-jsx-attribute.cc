/**
 * @file sp-jsx-attribute.cc
 * @brief JsxAttribute recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxAttribute production.
 * @code
 * <JsxAttribute> ::= <JsxName>
 *     | <JsxName> "=" <JsxValue>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxAttribute() {
    auto* node = Begin(K::JSX_ATTRIBUTE);
    Add(node, JsxName());
    if (Take(K::EQUALS_TOKEN)) {
        if (auto* value = JsxValue()) {
            Add(node, value);
        } else {
            node->end_  = Peek().start_;
            node->last_ = node->limit_ = Peek().byte_;
            return Complete(node);
        }
    }
    return Finish(node);
}

}
