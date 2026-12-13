/**
 * @file ir-do-statement.h
 * @brief Generated DoStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_DO_STATEMENT_H
#define TSCC_AST_NODES_IR_DO_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Runs the body at least once and repeats while the condition is truthy.
 */
class DoStatement final : public SyntaxNode<Kind::DO_STATEMENT> {
public:

    using SyntaxNode<Kind::DO_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the body child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Body() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the condition child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Condition() const noexcept {
        return Child(1);
    }
};

}

#endif
