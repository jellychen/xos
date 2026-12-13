/**
 * @file sp-expression-with-type-arguments.cc
 * @brief ExpressionWithTypeArguments recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExpressionWithTypeArguments production.
 * @code
 * <ExpressionWithTypeArguments> ::= <MemberPath> <TypeArguments>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ExpressionWithTypeArguments() {
    auto* operand = UnaryOperand();
    if (operand->kind_ == K::EXPRESSION_WITH_TYPE_ARGUMENTS) {
        return operand;
    }
    auto* node = Wrap(K::EXPRESSION_WITH_TYPE_ARGUMENTS, operand);
    TypeArguments(node);
    return Finish(node);
}

}
