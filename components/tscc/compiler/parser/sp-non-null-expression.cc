/**
 * @file sp-non-null-expression.cc
 * @brief NonNullExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The operand is complete. The caller has already ruled out a line break.
 * @code
 * <NonNullExpression> ::= "!"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::NonNullExpression(Node* left) {
    auto* node  = Wrap(K::NON_NULL_EXPRESSION, left);
    node->text_ = Peek().text_;
    ++index_;
    return Finish(node);
}

}
