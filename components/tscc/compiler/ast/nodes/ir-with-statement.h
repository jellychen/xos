/**
 * @file ir-with-statement.h
 * @brief Generated WithStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_WITH_STATEMENT_H
#define TSCC_AST_NODES_IR_WITH_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces an object environment during body evaluation in non-strict code.
 */
class WithStatement final : public SyntaxNode<Kind::WITH_STATEMENT> {
public:

    using SyntaxNode<Kind::WITH_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the object child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Object() const noexcept {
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
