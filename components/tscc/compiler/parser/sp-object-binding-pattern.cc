/**
 * @file sp-object-binding-pattern.cc
 * @brief ObjectBindingPattern recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ObjectBindingPattern production.
 * @code
 * <ObjectBindingPattern> ::= "{" <Bindings> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ObjectBindingPattern() {
    auto* node = Begin(K::OBJECT_BINDING_PATTERN);
    ++index_;
    Bindings(node, K::CLOSE_BRACE_TOKEN);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
