/**
 * @file sp-postfix-unary-expression.cc
 * @brief PostfixUnaryExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The operand is complete. The caller has already ruled out a line break.
 * @code
 * <PostfixUnaryExpression> ::= "++"
 *     | "--"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::PostfixUnaryExpression(Node* left) {
    auto* node  = Wrap(K::POSTFIX_UNARY_EXPRESSION, left);
    node->text_ = Peek().text_;
    ++index_;
    return Finish(node);
}

}
