/**
 * @file ir-conditional-type.h
 * @brief Generated ConditionalType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONDITIONAL_TYPE_H
#define TSCC_AST_NODES_IR_CONDITIONAL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Selects one of two result types by testing assignability.
 */
class ConditionalType final : public SyntaxNode<Kind::CONDITIONAL_TYPE> {
public:

    using SyntaxNode<Kind::CONDITIONAL_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the check child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Check() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the constraint child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Constraint() const noexcept {
        return Child(1);
    }

    /**
     * @brief Inspect the true type child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* TrueType() const noexcept {
        return Child(2);
    }

    /**
     * @brief Inspect the false type child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* FalseType() const noexcept {
        return Child(3);
    }
};

}

#endif
