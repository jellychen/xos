/**
 * @file ir-namespace-import.h
 * @brief Generated NamespaceImport production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMESPACE_IMPORT_H
#define TSCC_AST_NODES_IR_NAMESPACE_IMPORT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds the module namespace object to one local name.
 */
class NamespaceImport final : public SyntaxNode<Kind::NAMESPACE_IMPORT> {
public:

    using SyntaxNode<Kind::NAMESPACE_IMPORT>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }
};

}

#endif
