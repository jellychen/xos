/**
 * @file ir-named-tuple-member.h
 * @brief Generated NamedTupleMember production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMED_TUPLE_MEMBER_H
#define TSCC_AST_NODES_IR_NAMED_TUPLE_MEMBER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Gives a positional tuple element a descriptive label.
 */
class NamedTupleMember final : public SyntaxNode<Kind::NAMED_TUPLE_MEMBER> {
public:

    using SyntaxNode<Kind::NAMED_TUPLE_MEMBER>::SyntaxNode;

    /**
     * @brief Inspect the label child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Label() const noexcept {
        return Child(0);
    }
};

}

#endif
