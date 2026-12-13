/**
 * @file ir-shorthand-property-assignment.h
 * @brief Generated ShorthandPropertyAssignment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SHORTHAND_PROPERTY_ASSIGNMENT_H
#define TSCC_AST_NODES_IR_SHORTHAND_PROPERTY_ASSIGNMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Initializes a property from the same-named binding.
 */
class ShorthandPropertyAssignment final : public SyntaxNode<Kind::SHORTHAND_PROPERTY_ASSIGNMENT> {
public:

    using SyntaxNode<Kind::SHORTHAND_PROPERTY_ASSIGNMENT>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }
};

}

#endif
