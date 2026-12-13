/**
 * @file ir-template-literal-type-span.h
 * @brief Generated TemplateLiteralTypeSpan production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TEMPLATE_LITERAL_TYPE_SPAN_H
#define TSCC_AST_NODES_IR_TEMPLATE_LITERAL_TYPE_SPAN_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Substitutes one type and appends the following string fragment.
 */
class TemplateLiteralTypeSpan final : public SyntaxNode<Kind::TEMPLATE_LITERAL_TYPE_SPAN> {
public:

    using SyntaxNode<Kind::TEMPLATE_LITERAL_TYPE_SPAN>::SyntaxNode;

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
