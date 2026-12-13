/**
 * @file sp-await-expression.cc
 * @brief AwaitExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the AwaitExpression production.
 * @code
 * <AwaitExpression> ::= "await" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::AwaitExpression() {
    auto* node  = Begin(K::AWAIT_EXPRESSION);
    node->text_ = Peek().text_;
    ConsumeKeyword();
    Add(node, UnaryOperand());
    return Finish(node);
}

}
