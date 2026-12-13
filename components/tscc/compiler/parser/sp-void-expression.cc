/**
 * @file sp-void-expression.cc
 * @brief VoidExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the VoidExpression production.
 * @code
 * <VoidExpression> ::= "void" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::VoidExpression() {
    auto* node  = Begin(K::VOID_EXPRESSION);
    node->text_ = Peek().text_;
    ++index_;
    Add(node, UnaryOperand());
    return Finish(node);
}

}
