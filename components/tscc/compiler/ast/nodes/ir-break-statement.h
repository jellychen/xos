/**
 * @file ir-break-statement.h
 * @brief Generated BreakStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_BREAK_STATEMENT_H
#define TSCC_AST_NODES_IR_BREAK_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Exits the nearest breakable construct or named statement.
 */
class BreakStatement final : public SyntaxNode<Kind::BREAK_STATEMENT> {
public:

    using SyntaxNode<Kind::BREAK_STATEMENT>::SyntaxNode;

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
