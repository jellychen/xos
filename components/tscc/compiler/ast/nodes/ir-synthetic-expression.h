/**
 * @file ir-synthetic-expression.h
 * @brief Generated SyntheticExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SYNTHETIC_EXPRESSION_H
#define TSCC_AST_NODES_IR_SYNTHETIC_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Represents a checker-created expression with no directly parsed source construct.
 */
class SyntheticExpression final : public SyntaxNode<Kind::SYNTHETIC_EXPRESSION> {
public:

    using SyntaxNode<Kind::SYNTHETIC_EXPRESSION>::SyntaxNode;
};

}

#endif
