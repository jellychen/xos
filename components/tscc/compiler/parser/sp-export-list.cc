/**
 * @file sp-export-list.cc
 * @brief ExportList recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExportList production.
 * @code
 * <ExportList> ::= <ExportSpecifier>
 *     | <ExportSpecifier> "," <ExportList>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::ExportList(Node* node) {
    DelimitedList(node, List::EXPORTS);
}

}
