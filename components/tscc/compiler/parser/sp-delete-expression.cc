/**
 * @file sp-delete-expression.cc
 * @brief DeleteExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the DeleteExpression production.
 * @code
 * <DeleteExpression> ::= "delete" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::DeleteExpression() {
    auto* node  = Begin(K::DELETE_EXPRESSION);
    node->text_ = Peek().text_;
    ++index_;
    Add(node, UnaryOperand());
    return Finish(node);
}

}
