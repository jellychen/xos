/**
 * @file ir-jsx-spread-attribute.h
 * @brief Generated JsxSpreadAttribute production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_SPREAD_ATTRIBUTE_H
#define TSCC_AST_NODES_IR_JSX_SPREAD_ATTRIBUTE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Expands an object's properties into the current attribute list.
 */
class JsxSpreadAttribute final : public SyntaxNode<Kind::JSX_SPREAD_ATTRIBUTE> {
public:

    using SyntaxNode<Kind::JSX_SPREAD_ATTRIBUTE>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }
};

}

#endif
