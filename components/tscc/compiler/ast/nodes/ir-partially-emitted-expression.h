/**
 * @file ir-partially-emitted-expression.h
 * @brief Generated PartiallyEmittedExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PARTIALLY_EMITTED_EXPRESSION_H
#define TSCC_AST_NODES_IR_PARTIALLY_EMITTED_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Connects a transformed expression to its original source expression.
 */
class PartiallyEmittedExpression final : public SyntaxNode<Kind::PARTIALLY_EMITTED_EXPRESSION> {
public:

    using SyntaxNode<Kind::PARTIALLY_EMITTED_EXPRESSION>::SyntaxNode;
};

}

#endif
