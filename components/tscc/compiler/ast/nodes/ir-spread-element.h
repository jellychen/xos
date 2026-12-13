/**
 * @file ir-spread-element.h
 * @brief Generated SpreadElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SPREAD_ELEMENT_H
#define TSCC_AST_NODES_IR_SPREAD_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Expands an iterable into array elements or call arguments.
 */
class SpreadElement final : public SyntaxNode<Kind::SPREAD_ELEMENT> {
public:

    using SyntaxNode<Kind::SPREAD_ELEMENT>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }
};

}

#endif
