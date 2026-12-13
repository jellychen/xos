/**
 * @file ir-type-predicate.h
 * @brief Generated TypePredicate production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_PREDICATE_H
#define TSCC_AST_NODES_IR_TYPE_PREDICATE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Narrows the referenced parameter on a successful type guard.
 */
class TypePredicate final : public SyntaxNode<Kind::TYPE_PREDICATE> {
public:

    using SyntaxNode<Kind::TYPE_PREDICATE>::SyntaxNode;

    /**
     * @brief Inspect the parameter child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Parameter() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the target child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Target() const noexcept {
        return Child(1);
    }
};

}

#endif
