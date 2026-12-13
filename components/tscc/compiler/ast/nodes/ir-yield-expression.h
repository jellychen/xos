/**
 * @file ir-yield-expression.h
 * @brief Generated YieldExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_YIELD_EXPRESSION_H
#define TSCC_AST_NODES_IR_YIELD_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Suspends a generator and exposes the yielded value to its consumer.
 */
class YieldExpression final : public SyntaxNode<Kind::YIELD_EXPRESSION> {
public:

    using SyntaxNode<Kind::YIELD_EXPRESSION>::SyntaxNode;
};

}

#endif
