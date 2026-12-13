/**
 * @file ir-element-access-expression.h
 * @brief Generated ElementAccessExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ELEMENT_ACCESS_EXPRESSION_H
#define TSCC_AST_NODES_IR_ELEMENT_ACCESS_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates a receiver and key to select a property dynamically.
 */
class ElementAccessExpression final : public SyntaxNode<Kind::ELEMENT_ACCESS_EXPRESSION> {
public:

    using SyntaxNode<Kind::ELEMENT_ACCESS_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the receiver child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Receiver() const noexcept {
        return Child(0);
    }
};

}

#endif
