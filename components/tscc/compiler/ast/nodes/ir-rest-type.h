/**
 * @file ir-rest-type.h
 * @brief Generated RestType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_REST_TYPE_H
#define TSCC_AST_NODES_IR_REST_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Expands a variadic sequence of tuple elements.
 */
class RestType final : public SyntaxNode<Kind::REST_TYPE> {
public:

    using SyntaxNode<Kind::REST_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the element child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Element() const noexcept {
        return Child(0);
    }
};

}

#endif
