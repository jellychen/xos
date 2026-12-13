/**
 * @file ir-while-statement.h
 * @brief Generated WhileStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_WHILE_STATEMENT_H
#define TSCC_AST_NODES_IR_WHILE_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Tests the condition before each iteration of the body.
 */
class WhileStatement final : public SyntaxNode<Kind::WHILE_STATEMENT> {
public:

    using SyntaxNode<Kind::WHILE_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the condition child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Condition() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the body child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Body() const noexcept {
        return Child(1);
    }
};

}

#endif
