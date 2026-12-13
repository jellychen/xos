/**
 * @file ir-enum-member.h
 * @brief Generated EnumMember production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ENUM_MEMBER_H
#define TSCC_AST_NODES_IR_ENUM_MEMBER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Declares one enum constant with an inferred or explicit value.
 */
class EnumMember final : public SyntaxNode<Kind::ENUM_MEMBER> {
public:

    using SyntaxNode<Kind::ENUM_MEMBER>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the initializer child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Initializer() const noexcept {
        return Child(1);
    }
};

}

#endif
