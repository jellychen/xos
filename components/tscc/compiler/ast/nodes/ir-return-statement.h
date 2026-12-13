/**
 * @file ir-return-statement.h
 * @brief Generated ReturnStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_RETURN_STATEMENT_H
#define TSCC_AST_NODES_IR_RETURN_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Ends the current function with the optional result or undefined.
 */
class ReturnStatement final : public SyntaxNode<Kind::RETURN_STATEMENT> {
public:

    using SyntaxNode<Kind::RETURN_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the result child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Result() const noexcept {
        return Child(0);
    }
};

}

#endif
