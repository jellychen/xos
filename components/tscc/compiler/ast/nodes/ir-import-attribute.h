/**
 * @file ir-import-attribute.h
 * @brief Generated ImportAttribute production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_ATTRIBUTE_H
#define TSCC_AST_NODES_IR_IMPORT_ATTRIBUTE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Associates one loader attribute name with its required value.
 */
class ImportAttribute final : public SyntaxNode<Kind::IMPORT_ATTRIBUTE> {
public:

    using SyntaxNode<Kind::IMPORT_ATTRIBUTE>::SyntaxNode;

    /**
     * @brief Inspect the name child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Name() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the value child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Value() const noexcept {
        return Child(1);
    }
};

}

#endif
