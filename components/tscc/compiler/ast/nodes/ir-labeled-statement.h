/**
 * @file ir-labeled-statement.h
 * @brief Generated LabeledStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_LABELED_STATEMENT_H
#define TSCC_AST_NODES_IR_LABELED_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Names a statement as a target for control transfers.
 */
class LabeledStatement final : public SyntaxNode<Kind::LABELED_STATEMENT> {
public:

    using SyntaxNode<Kind::LABELED_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the label child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Label() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the statement child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Statement() const noexcept {
        return Child(1);
    }
};

}

#endif
