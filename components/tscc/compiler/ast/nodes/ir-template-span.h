/**
 * @file ir-template-span.h
 * @brief Generated TemplateSpan production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TEMPLATE_SPAN_H
#define TSCC_AST_NODES_IR_TEMPLATE_SPAN_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates one substitution and appends its following literal fragment.
 */
class TemplateSpan final : public SyntaxNode<Kind::TEMPLATE_SPAN> {
public:

    using SyntaxNode<Kind::TEMPLATE_SPAN>::SyntaxNode;

    /**
     * @brief Inspect the substitution child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Substitution() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the fragment child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Fragment() const noexcept {
        return Child(1);
    }
};

}

#endif
