/**
 * @file ir-throw-statement.h
 * @brief Generated ThrowStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_THROW_STATEMENT_H
#define TSCC_AST_NODES_IR_THROW_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Raises the evaluated exception and leaves normal control flow.
 */
class ThrowStatement final : public SyntaxNode<Kind::THROW_STATEMENT> {
public:

    using SyntaxNode<Kind::THROW_STATEMENT>::SyntaxNode;

    /**
     * @brief Inspect the exception child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Exception() const noexcept {
        return Child(0);
    }
};

}

#endif
