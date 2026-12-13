/**
 * @file sp-expression.cc
 * @brief Expression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Expression production.
 * @code
 * <Expression> ::= <Assignment> <CommaTail>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Expression() {
    return CommaTail(Assignment());
}

}
