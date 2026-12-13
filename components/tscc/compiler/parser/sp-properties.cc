/**
 * @file sp-properties.cc
 * @brief Properties recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Properties production.
 * @code
 * <Properties> ::= <Property>
 *     | <Property> "," <Properties>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Properties(Node* node) {
    DelimitedList(node, List::PROPERTIES);
}

}
