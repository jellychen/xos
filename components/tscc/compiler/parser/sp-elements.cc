/**
 * @file sp-elements.cc
 * @brief Elements recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Elements production.
 * @code
 * <Elements> ::= <Element>
 *     | <Element> "," <Elements>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 * @param close Closing delimiter for the current list.
 */
void Parser::Elements(Node* node, K close) {
    DelimitedList(node, close == K::CLOSE_PAREN_TOKEN ? List::ARGUMENTS : List::ARRAY);
}

}
