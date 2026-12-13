/**
 * @file ir-type-reference.h
 * @brief Generated TypeReference production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_REFERENCE_H
#define TSCC_AST_NODES_IR_TYPE_REFERENCE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Resolves a named type and instantiates its optional type arguments.
 */
class TypeReference final : public SyntaxNode<Kind::TYPE_REFERENCE> {
public:

    using SyntaxNode<Kind::TYPE_REFERENCE>::SyntaxNode;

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
