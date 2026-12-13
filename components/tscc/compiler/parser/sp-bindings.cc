/**
 * @file sp-bindings.cc
 * @brief Bindings recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Bindings production.
 * @code
 * <Bindings> ::= <BindingElement>
 *     | <BindingElement> "," <Bindings>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 * @param close Closing delimiter for the current list.
 */
void Parser::Bindings(Node* node, K close) {
    DelimitedList(
        node, close == K::CLOSE_BRACE_TOKEN ? List::OBJECT_BINDINGS : List::ARRAY_BINDINGS);
}

}
