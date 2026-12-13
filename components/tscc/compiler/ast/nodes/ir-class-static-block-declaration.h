/**
 * @file ir-class-static-block-declaration.h
 * @brief Generated ClassStaticBlockDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CLASS_STATIC_BLOCK_DECLARATION_H
#define TSCC_AST_NODES_IR_CLASS_STATIC_BLOCK_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Runs a block once during class evaluation.
 */
class ClassStaticBlockDeclaration final : public SyntaxNode<Kind::CLASS_STATIC_BLOCK_DECLARATION> {
public:

    using SyntaxNode<Kind::CLASS_STATIC_BLOCK_DECLARATION>::SyntaxNode;

    /**
     * @brief Inspect the body child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Body() const noexcept {
        return Child(0);
    }
};

}

#endif
