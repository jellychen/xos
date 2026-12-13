/**
 * @file ir-switch-statement.h
 * @brief Generated SwitchStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SWITCH_STATEMENT_H
#define TSCC_AST_NODES_IR_SWITCH_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates the selector once and transfers control to a matching clause.
 */
class SwitchStatement final : public SyntaxNode<Kind::SWITCH_STATEMENT> {
public:

    using SyntaxNode<Kind::SWITCH_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the selector child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Selector() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the clauses child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Clauses() const noexcept {
        return Child(1);
    }
};

}

#endif
