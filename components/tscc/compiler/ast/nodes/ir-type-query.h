/**
 * @file ir-type-query.h
 * @brief Generated TypeQuery production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_QUERY_H
#define TSCC_AST_NODES_IR_TYPE_QUERY_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Obtains the static type of a value without evaluating it.
 */
class TypeQuery final : public SyntaxNode<Kind::TYPE_QUERY> {
public:

    using SyntaxNode<Kind::TYPE_QUERY>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }
};

}

#endif
