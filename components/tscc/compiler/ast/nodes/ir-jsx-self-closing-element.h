/**
 * @file ir-jsx-self-closing-element.h
 * @brief Generated JsxSelfClosingElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_SELF_CLOSING_ELEMENT_H
#define TSCC_AST_NODES_IR_JSX_SELF_CLOSING_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Creates an element without a separate closing tag or children.
 */
class JsxSelfClosingElement final : public SyntaxNode<Kind::JSX_SELF_CLOSING_ELEMENT> {
public:

    using SyntaxNode<Kind::JSX_SELF_CLOSING_ELEMENT>::SyntaxNode;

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
