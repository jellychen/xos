/**
 * @file ir-infer-type.h
 * @brief Generated InferType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_INFER_TYPE_H
#define TSCC_AST_NODES_IR_INFER_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces a type variable inferred while matching a conditional type.
 */
class InferType final : public SyntaxNode<Kind::INFER_TYPE> {
public:

    using SyntaxNode<Kind::INFER_TYPE>::SyntaxNode;

    /**
     * @brief Inspect the parameter child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Parameter() const noexcept {
        return Child(0);
    }
};

}

#endif
