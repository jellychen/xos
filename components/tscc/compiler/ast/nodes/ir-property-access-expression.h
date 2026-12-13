/**
 * @file ir-property-access-expression.h
 * @brief Generated PropertyAccessExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PROPERTY_ACCESS_EXPRESSION_H
#define TSCC_AST_NODES_IR_PROPERTY_ACCESS_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Reads a named property, short-circuiting the optional chain for nullish receivers.
 */
class PropertyAccessExpression final : public SyntaxNode<Kind::PROPERTY_ACCESS_EXPRESSION> {
public:

    using SyntaxNode<Kind::PROPERTY_ACCESS_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the receiver child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Receiver() const noexcept {
        return Child(0);
    }
};

}

#endif
