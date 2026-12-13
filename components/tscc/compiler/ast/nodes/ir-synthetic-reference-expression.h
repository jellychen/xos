/**
 * @file ir-synthetic-reference-expression.h
 * @brief Generated SyntheticReferenceExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SYNTHETIC_REFERENCE_EXPRESSION_H
#define TSCC_AST_NODES_IR_SYNTHETIC_REFERENCE_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Represents a compiler-created reference used during transformation.
 */
class SyntheticReferenceExpression final : public SyntaxNode<Kind::SYNTHETIC_REFERENCE_EXPRESSION> {
public:

    using SyntaxNode<Kind::SYNTHETIC_REFERENCE_EXPRESSION>::SyntaxNode;
};

}

#endif
