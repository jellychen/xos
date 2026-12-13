/**
 * @file ir-property-assignment.h
 * @brief Generated PropertyAssignment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PROPERTY_ASSIGNMENT_H
#define TSCC_AST_NODES_IR_PROPERTY_ASSIGNMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Initializes the named object property from the value expression.
 */
class PropertyAssignment final : public SyntaxNode<Kind::PROPERTY_ASSIGNMENT> {
public:

    using SyntaxNode<Kind::PROPERTY_ASSIGNMENT>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the initializer child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Initializer() const noexcept {
        return Child(1);
    }
};

}

#endif
