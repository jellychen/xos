/**
 * @file sp-type-of-expression.cc
 * @brief TypeOfExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeOfExpression production.
 * @code
 * <TypeOfExpression> ::= "typeof" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeOfExpression() {
    auto* node  = Begin(K::TYPE_OF_EXPRESSION);
    node->text_ = Peek().text_;
    ++index_;
    Add(node, UnaryOperand());
    return Finish(node);
}

}
