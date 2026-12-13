/**
 * @file ir-if-statement.h
 * @brief Generated IfStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IF_STATEMENT_H
#define TSCC_AST_NODES_IR_IF_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates the condition once and selects at most one statement.
 */
class IfStatement final : public SyntaxNode<Kind::IF_STATEMENT> {
public:

    using SyntaxNode<Kind::IF_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the condition child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Condition() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the then branch child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* ThenBranch() const noexcept {
        return Child(1);
    }

    /**
     * @brief Inspect the else branch child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* ElseBranch() const noexcept {
        return Child(2);
    }
};

}

#endif
