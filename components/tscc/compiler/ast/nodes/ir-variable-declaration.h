/**
 * @file ir-variable-declaration.h
 * @brief Generated VariableDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_VARIABLE_DECLARATION_H
#define TSCC_AST_NODES_IR_VARIABLE_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds a name or pattern to an optional initializer under an optional type annotation.
 */
class VariableDeclaration final : public SyntaxNode<Kind::VARIABLE_DECLARATION> {
public:

    using SyntaxNode<Kind::VARIABLE_DECLARATION>::SyntaxNode;

    /**
     * @brief Inspect the binding child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Binding() const noexcept {
        return Child(0);
    }
};

}

#endif
