/**
 * @file ir-jsx-opening-element.h
 * @brief Generated JsxOpeningElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_OPENING_ELEMENT_H
#define TSCC_AST_NODES_IR_JSX_OPENING_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Supplies the tag and attributes for an element with children.
 */
class JsxOpeningElement final : public SyntaxNode<Kind::JSX_OPENING_ELEMENT> {
public:

    using SyntaxNode<Kind::JSX_OPENING_ELEMENT>::SyntaxNode;

    /**
     * @brief Inspect the tag child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Tag() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the attributes child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Attributes() const noexcept {
        return Child(1);
    }
};

}

#endif
