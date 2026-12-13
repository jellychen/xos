/**
 * @file ir-qualified-name.h
 * @brief Generated QualifiedName production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_QUALIFIED_NAME_H
#define TSCC_AST_NODES_IR_QUALIFIED_NAME_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Resolves a member within a namespace or type-qualified name.
 */
class QualifiedName final : public SyntaxNode<Kind::QUALIFIED_NAME> {
public:

    using SyntaxNode<Kind::QUALIFIED_NAME>::SyntaxNode;

    /**
     * @brief Inspect the left child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Left() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the right child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Right() const noexcept {
        return Child(1);
    }
};

}

#endif
