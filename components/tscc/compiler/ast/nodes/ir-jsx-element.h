/**
 * @file ir-jsx-element.h
 * @brief Generated JsxElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_ELEMENT_H
#define TSCC_AST_NODES_IR_JSX_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Pairs a start tag with its children and closing tag.
 */
class JsxElement final : public SyntaxNode<Kind::JSX_ELEMENT> {
public:

    using SyntaxNode<Kind::JSX_ELEMENT>::SyntaxNode;

    /**
     * @brief Inspect the opening child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Opening() const noexcept {
        return Child(0);
    }
};

}

#endif
