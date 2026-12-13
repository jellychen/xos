/**
 * @file ir-jsx-closing-element.h
 * @brief Generated JsxClosingElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_CLOSING_ELEMENT_H
#define TSCC_AST_NODES_IR_JSX_CLOSING_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Ends the current element and identifies the matching tag.
 */
class JsxClosingElement final : public SyntaxNode<Kind::JSX_CLOSING_ELEMENT> {
public:

    using SyntaxNode<Kind::JSX_CLOSING_ELEMENT>::SyntaxNode;

    /**
     * @brief Inspect the tag child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Tag() const noexcept {
        return Child(0);
    }
};

}

#endif
