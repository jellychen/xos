/**
 * @file ir-syntax-node.h
 * @brief Compile-time binding between a C++ node type and its TypeScript discriminant.
 */

#ifndef TSCC_AST_IR_SYNTAX_NODE_H
#define TSCC_AST_IR_SYNTAX_NODE_H

#include "ir-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Bind an immutable kind to each concrete syntax class and token specialization.
 * @tparam Category TypeScript 7.0.2 SyntaxKind value.
 */
template <Kind Category>
class SyntaxNode : public Node {
public:

    /**
     * @brief Static kind used when building the arena's dispatch table.
     */
    static constexpr Kind category_ = Category;

    /**
     * @brief Initialize the tree links for this category.
     * @param pool Arena-owned storage for child links.
     */
    explicit SyntaxNode(std::pmr::memory_resource* pool) : Node(Category, pool) {
    }
};

}

#endif
