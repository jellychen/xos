/**
 * @file sp-import-list.cc
 * @brief ImportList recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportList production.
 * @code
 * <ImportList> ::= <ImportSpecifier>
 *     | <ImportSpecifier> "," <ImportList>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::ImportList(Node* node) {
    DelimitedList(node, List::IMPORTS);
}

}
