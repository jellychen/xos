/**
 * @file ir-optional-type.h
 * @brief Generated OptionalType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_OPTIONAL_TYPE_H
#define TSCC_AST_NODES_IR_OPTIONAL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Allows a tuple element to be omitted.
 */
class OptionalType final : public SyntaxNode<Kind::OPTIONAL_TYPE> {
public:

    using SyntaxNode<Kind::OPTIONAL_TYPE>::SyntaxNode;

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
