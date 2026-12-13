/**
 * @file ir-function-expression.h
 * @brief Generated FunctionExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FUNCTION_EXPRESSION_H
#define TSCC_AST_NODES_IR_FUNCTION_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Produces a callable value with a dynamic receiver and local parameter scope.
 */
class FunctionExpression final : public SyntaxNode<Kind::FUNCTION_EXPRESSION> {
public:

    using SyntaxNode<Kind::FUNCTION_EXPRESSION>::SyntaxNode;
};

}

#endif
