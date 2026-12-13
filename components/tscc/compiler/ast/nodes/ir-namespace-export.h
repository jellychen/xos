/**
 * @file ir-namespace-export.h
 * @brief Generated NamespaceExport production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMESPACE_EXPORT_H
#define TSCC_AST_NODES_IR_NAMESPACE_EXPORT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Re-exports a namespace under one public name.
 */
class NamespaceExport final : public SyntaxNode<Kind::NAMESPACE_EXPORT> {
public:

    using SyntaxNode<Kind::NAMESPACE_EXPORT>::SyntaxNode;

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
