/**
 * @file ir-namespace-export-declaration.h
 * @brief Generated NamespaceExportDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMESPACE_EXPORT_DECLARATION_H
#define TSCC_AST_NODES_IR_NAMESPACE_EXPORT_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Makes a module visible as a global namespace in declaration files.
 */
class NamespaceExportDeclaration final : public SyntaxNode<Kind::NAMESPACE_EXPORT_DECLARATION> {
public:

    using SyntaxNode<Kind::NAMESPACE_EXPORT_DECLARATION>::SyntaxNode;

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
