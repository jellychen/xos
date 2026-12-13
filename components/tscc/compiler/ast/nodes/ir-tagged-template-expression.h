/**
 * @file ir-tagged-template-expression.h
 * @brief Generated TaggedTemplateExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TAGGED_TEMPLATE_EXPRESSION_H
#define TSCC_AST_NODES_IR_TAGGED_TEMPLATE_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Calls the tag with cooked and raw template fragments and substitutions.
 */
class TaggedTemplateExpression final : public SyntaxNode<Kind::TAGGED_TEMPLATE_EXPRESSION> {
public:

    using SyntaxNode<Kind::TAGGED_TEMPLATE_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the tag child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Tag() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the template child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Template() const noexcept {
        return Child(1);
    }
};

}

#endif
