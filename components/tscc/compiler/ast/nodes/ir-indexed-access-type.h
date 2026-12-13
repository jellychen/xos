/**
 * @file ir-indexed-access-type.h
 * @brief Generated IndexedAccessType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_INDEXED_ACCESS_TYPE_H
#define TSCC_AST_NODES_IR_INDEXED_ACCESS_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Selects a property type using another type as its key.
 */
class IndexedAccessType final : public SyntaxNode<Kind::INDEXED_ACCESS_TYPE> {
public:

    using SyntaxNode<Kind::INDEXED_ACCESS_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the object child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Object() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the index child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Index() const noexcept {
        return Child(1);
    }
};

}

#endif
