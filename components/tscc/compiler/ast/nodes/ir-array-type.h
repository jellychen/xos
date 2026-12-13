/**
 * @file ir-array-type.h
 * @brief Generated ArrayType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ARRAY_TYPE_H
#define TSCC_AST_NODES_IR_ARRAY_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Constructs an array type from its element type.
 */
class ArrayType final : public SyntaxNode<Kind::ARRAY_TYPE> {
public:

    using SyntaxNode<Kind::ARRAY_TYPE>::SyntaxNode;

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
