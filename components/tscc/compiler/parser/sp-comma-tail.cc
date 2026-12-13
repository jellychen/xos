/**
 * @file sp-comma-tail.cc
 * @brief CommaTail recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the CommaTail production.
 * @code
 * <CommaTail> ::= "," <Assignment> <CommaTail>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::CommaTail(Node* left) {
    while (At(K::COMMA_TOKEN)) {
        auto* node = Wrap(K::BINARY_EXPRESSION, left);
        Add(node, Leaf());
        Add(node, Assignment());
        left = Finish(node);
    }
    return left;
}

}
