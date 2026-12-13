/**
 * @file ir-spread-assignment.h
 * @brief Generated SpreadAssignment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SPREAD_ASSIGNMENT_H
#define TSCC_AST_NODES_IR_SPREAD_ASSIGNMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Copies enumerable own properties into the object being built.
 */
class SpreadAssignment final : public SyntaxNode<Kind::SPREAD_ASSIGNMENT> {
public:

    using SyntaxNode<Kind::SPREAD_ASSIGNMENT>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }
};

}

#endif
