/**
 * @file ir-template-literal-type.h
 * @brief Generated TemplateLiteralType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TEMPLATE_LITERAL_TYPE_H
#define TSCC_AST_NODES_IR_TEMPLATE_LITERAL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Constructs string literal types by combining fixed text and type substitutions.
 */
class TemplateLiteralType final : public SyntaxNode<Kind::TEMPLATE_LITERAL_TYPE> {
public:

    using SyntaxNode<Kind::TEMPLATE_LITERAL_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the head child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Head() const noexcept {
        return Child(0);
    }
};

}

#endif
