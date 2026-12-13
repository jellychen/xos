/**
 * @file ir-continue-statement.h
 * @brief Generated ContinueStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONTINUE_STATEMENT_H
#define TSCC_AST_NODES_IR_CONTINUE_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Transfers control to the next iteration of the nearest or named loop.
 */
class ContinueStatement final : public SyntaxNode<Kind::CONTINUE_STATEMENT> {
public:

    using SyntaxNode<Kind::CONTINUE_STATEMENT>::SyntaxNode;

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
