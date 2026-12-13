/**
 * @file ir-external-module-reference.h
 * @brief Generated ExternalModuleReference production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXTERNAL_MODULE_REFERENCE_H
#define TSCC_AST_NODES_IR_EXTERNAL_MODULE_REFERENCE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Identifies a required module by its string specifier.
 */
class ExternalModuleReference final : public SyntaxNode<Kind::EXTERNAL_MODULE_REFERENCE> {
public:

    using SyntaxNode<Kind::EXTERNAL_MODULE_REFERENCE>::SyntaxNode;

    /**
     * @brief Inspect the specifier child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Specifier() const noexcept {
        return Child(0);
    }
};

}

#endif
