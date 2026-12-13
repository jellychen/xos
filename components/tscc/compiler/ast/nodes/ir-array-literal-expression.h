/**
 * @file ir-array-literal-expression.h
 * @brief Generated ArrayLiteralExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ARRAY_LITERAL_EXPRESSION_H
#define TSCC_AST_NODES_IR_ARRAY_LITERAL_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Builds an array by evaluating elements and expanding iterables from left to right.
 */
class ArrayLiteralExpression final : public SyntaxNode<Kind::ARRAY_LITERAL_EXPRESSION> {
public:

    using SyntaxNode<Kind::ARRAY_LITERAL_EXPRESSION>::SyntaxNode;
};

}

#endif
