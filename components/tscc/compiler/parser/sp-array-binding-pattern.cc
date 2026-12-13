/**
 * @file sp-array-binding-pattern.cc
 * @brief ArrayBindingPattern recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ArrayBindingPattern production.
 * @code
 * <ArrayBindingPattern> ::= "[" <Bindings> "]"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ArrayBindingPattern() {
    auto* node = Begin(K::ARRAY_BINDING_PATTERN);
    ++index_;
    Bindings(node, K::CLOSE_BRACKET_TOKEN);
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
