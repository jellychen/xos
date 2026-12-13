/**
 * @file ir-omitted-expression.h
 * @brief Generated OmittedExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_OMITTED_EXPRESSION_H
#define TSCC_AST_NODES_IR_OMITTED_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Reserves a hole in an array literal or destructuring pattern.
 */
class OmittedExpression final : public SyntaxNode<Kind::OMITTED_EXPRESSION> {
public:

    using SyntaxNode<Kind::OMITTED_EXPRESSION>::SyntaxNode;
};

}

#endif
