/**
 * @file sp-spread-assignment.cc
 * @brief SpreadAssignment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SpreadAssignment production.
 * @code
 * <SpreadAssignment> ::= "..." <Assignment>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::SpreadAssignment() {
    auto* node = Begin(K::SPREAD_ASSIGNMENT);
    ++index_;
    Add(node, Assignment());
    return Finish(node);
}

}
