/**
 * @file ir-for-in-statement.h
 * @brief Generated ForInStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FOR_IN_STATEMENT_H
#define TSCC_AST_NODES_IR_FOR_IN_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds each enumerable property key before executing the body.
 */
class ForInStatement final : public SyntaxNode<Kind::FOR_IN_STATEMENT> {
public:

    using SyntaxNode<Kind::FOR_IN_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the binding child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Binding() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the object child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Object() const noexcept {
        return Child(1);
    }

    /**
     * @brief Inspect the body child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Body() const noexcept {
        return Child(2);
    }
};

}

#endif
