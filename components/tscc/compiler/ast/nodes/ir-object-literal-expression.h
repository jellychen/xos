/**
 * @file ir-object-literal-expression.h
 * @brief Generated ObjectLiteralExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_OBJECT_LITERAL_EXPRESSION_H
#define TSCC_AST_NODES_IR_OBJECT_LITERAL_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Creates an object with properties evaluated in source order.
 */
class ObjectLiteralExpression final : public SyntaxNode<Kind::OBJECT_LITERAL_EXPRESSION> {
public:

    using SyntaxNode<Kind::OBJECT_LITERAL_EXPRESSION>::SyntaxNode;
};

}

#endif
