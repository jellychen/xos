/**
 * @file ir-new-expression.h
 * @brief Generated NewExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NEW_EXPRESSION_H
#define TSCC_AST_NODES_IR_NEW_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Allocates an instance by calling the target constructor.
 */
class NewExpression final : public SyntaxNode<Kind::NEW_EXPRESSION> {
public:

    using SyntaxNode<Kind::NEW_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the constructor target child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* ConstructorTarget() const noexcept {
        return Child(0);
    }
};

}

#endif
