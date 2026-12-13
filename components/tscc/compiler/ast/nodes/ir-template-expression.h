/**
 * @file ir-template-expression.h
 * @brief Generated TemplateExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TEMPLATE_EXPRESSION_H
#define TSCC_AST_NODES_IR_TEMPLATE_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Produces a string from literal fragments and evaluated substitutions.
 */
class TemplateExpression final : public SyntaxNode<Kind::TEMPLATE_EXPRESSION> {
public:

    using SyntaxNode<Kind::TEMPLATE_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the head child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Head() const noexcept {
        return Child(0);
    }
};

}

#endif
