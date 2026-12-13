/**
 * @file ir-class-expression.h
 * @brief Generated ClassExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CLASS_EXPRESSION_H
#define TSCC_AST_NODES_IR_CLASS_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates a class definition as a constructor value.
 */
class ClassExpression final : public SyntaxNode<Kind::CLASS_EXPRESSION> {
public:

    using SyntaxNode<Kind::CLASS_EXPRESSION>::SyntaxNode;
};

}

#endif
