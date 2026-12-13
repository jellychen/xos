/**
 * @file sp-as-expression.cc
 * @brief AsExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The value is complete. Read the contextual operator and its type operand.
 * @code
 * <AsExpression> ::= "as" <Type>
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::AsExpression(Node* left) {
    auto* node = Wrap(K::AS_EXPRESSION, left);
    ++index_;
    Add(node, Type());
    return Finish(node);
}

}
