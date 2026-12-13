/**
 * @file ir-decorator.h
 * @brief Generated Decorator production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_DECORATOR_H
#define TSCC_AST_NODES_IR_DECORATOR_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Applies a decorator expression to its enclosing declaration.
 */
class Decorator final : public SyntaxNode<Kind::DECORATOR> {
public:

    using SyntaxNode<Kind::DECORATOR>::SyntaxNode;

    /**
     * @brief Inspect the expression child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Expression() const noexcept {
        return Child(0);
    }
};

}

#endif
