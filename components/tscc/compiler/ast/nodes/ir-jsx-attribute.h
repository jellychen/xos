/**
 * @file ir-jsx-attribute.h
 * @brief Generated JsxAttribute production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_ATTRIBUTE_H
#define TSCC_AST_NODES_IR_JSX_ATTRIBUTE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Assigns a literal or embedded expression to an element property.
 */
class JsxAttribute final : public SyntaxNode<Kind::JSX_ATTRIBUTE> {
public:

    using SyntaxNode<Kind::JSX_ATTRIBUTE>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the value child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Value() const noexcept {
        return Child(1);
    }
};

}

#endif
