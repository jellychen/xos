/**
 * @file sp-satisfies-expression.cc
 * @brief SatisfiesExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The value is complete. Read the contextual operator and its type operand.
 * @code
 * <SatisfiesExpression> ::= "satisfies" <Type>
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::SatisfiesExpression(Node* left) {
    auto* node = Wrap(K::SATISFIES_EXPRESSION, left);
    ++index_;
    Add(node, Type());
    return Finish(node);
}

}
