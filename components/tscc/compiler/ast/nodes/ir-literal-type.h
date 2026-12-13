/**
 * @file ir-literal-type.h
 * @brief Generated LiteralType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_LITERAL_TYPE_H
#define TSCC_AST_NODES_IR_LITERAL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Restricts values to the represented literal.
 */
class LiteralType final : public SyntaxNode<Kind::LITERAL_TYPE> {
public:

    using SyntaxNode<Kind::LITERAL_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the literal child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Literal() const noexcept {
        return Child(0);
    }
};

}

#endif
