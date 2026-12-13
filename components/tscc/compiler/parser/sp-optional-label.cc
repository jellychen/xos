/**
 * @file sp-optional-label.cc
 * @brief OptionalLabel recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalLabel production.
 * @code
 * <OptionalLabel> ::= <Identifier>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalLabel(Node* node) {
    if (!Peek().newline_ && Peek().kind_ >= K::IDENTIFIER) {
        Add(node, At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext) ? Missing(1003) : Name());
    }
}

}
