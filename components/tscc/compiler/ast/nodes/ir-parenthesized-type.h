/**
 * @file ir-parenthesized-type.h
 * @brief Generated ParenthesizedType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PARENTHESIZED_TYPE_H
#define TSCC_AST_NODES_IR_PARENTHESIZED_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves grouping and changes type-operator precedence.
 */
class ParenthesizedType final : public SyntaxNode<Kind::PARENTHESIZED_TYPE> {
public:

    using SyntaxNode<Kind::PARENTHESIZED_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the inner child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Inner() const noexcept {
        return Child(0);
    }
};

}

#endif
