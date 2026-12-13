/**
 * @file ir-computed-property-name.h
 * @brief Generated ComputedPropertyName production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_COMPUTED_PROPERTY_NAME_H
#define TSCC_AST_NODES_IR_COMPUTED_PROPERTY_NAME_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates an expression to determine a property key.
 */
class ComputedPropertyName final : public SyntaxNode<Kind::COMPUTED_PROPERTY_NAME> {
public:

    using SyntaxNode<Kind::COMPUTED_PROPERTY_NAME>::SyntaxNode;

    /**
     * @brief Inspect the expression child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Expression() const noexcept {
        return Child(0);
    }
};

}

#endif
