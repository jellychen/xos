/**
 * @file ir-node.h
 * @brief Parent links, ordered traversal and source provenance for all syntax nodes.
 */

#ifndef TSCC_AST_IR_NODE_H
#define TSCC_AST_IR_NODE_H

#include "ir-kind.h"

#include <memory_resource>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::TSCC {

class Arena;

/**
 * @brief Base of one arena-owned syntax tree. Each node has at most one parent.
 * @details The program owns all nodes, so detaching a child never frees it. Tree mutations
 * invalidate borrowed child spans. Keep the program alive while inspecting any node.
 */
class Node {
public:

    /**
     * @brief Destroy the child index. The arena separately destroys each child.
     */
    virtual ~Node() = default;

    /**
     * @brief Disallow copying parent and child links between trees.
     * @param other Noncopyable tree node.
     */
    Node(const Node& other) = delete;

    /**
     * @brief Preserve the identity of a node referenced by its children.
     * @param other Noncopyable tree node.
     * @return Assignment is unavailable.
     */
    Node& operator=(const Node& other) = delete;

    /**
     * @brief Inspect the enclosing syntax.
     * @return Parent or null for a root or a detached node.
     */
    [[nodiscard]] const Node* Parent() const noexcept {
        return parent_;
    }

    /**
     * @brief Visit the same child order as TypeScript forEachChild.
     * @return Borrowed links valid until the next structural change.
     */
    [[nodiscard]] std::span<Node* const> Children() const noexcept {
        return children_;
    }

    /**
     * @brief Inspect a child without indexing past a recovered or incomplete production.
     * @param index Zero-based traversal position.
     * @return Borrowed child or null when absent.
     */
    [[nodiscard]] const Node* Child(size_t index) const noexcept {
        return index < children_.size() ? children_[index] : nullptr;
    }

    /**
     * @brief Attach a detached child and update its parent link.
     * @param child Subtree in the same arena.
     * @throws std::logic_error On duplicate ownership, a cycle or different arenas.
     */
    void Append(Node& child);

    /**
     * @brief Insert a detached child at a specific grammar position.
     * @param index Position before the current child or the end.
     * @param child Detached node from the same allocation domain.
     * @throws std::logic_error For an invalid index, owner or cycle.
     */
    void Insert(size_t index, Node& child);

    /**
     * @brief Remove one child while preserving sibling order.
     * @param index Zero-based traversal position.
     * @return Detached subtree or null for an invalid index.
     */
    [[nodiscard]] Node* Detach(size_t index) noexcept;

    /**
     * @brief Copy source ranges, flags and spelling without copying tree edges.
     * @param source Existing syntax in the same program.
     */
    void CopySource(const Node& source) noexcept;

    /**
     * @brief Concrete syntax category, fixed for the entire node lifetime.
     */
    const Kind kind_;

    /**
     * @brief TypeScript context and subtree flags.
     */
    unsigned flags_ = 0;

    /**
     * @brief Whether a declaration has an initializer or a counted loop lacks a condition.
     */
    bool has_initializer_ = false;
    bool unconditional_   = false;

    /**
     * @brief A counted loop with a literal false test never enters its body.
     */
    bool never_enters_ = false;

    /**
     * @brief Counted loop header includes an increment expression before the body.
     */
    bool has_increment_ = false;

    /**
     * @brief Full start, trimmed start and exclusive end in UTF-16 code units.
     */
    size_t pos_ = 0, start_ = 0, end_ = 0;

    /**
     * @brief TypeScript uses -1 for a generated node without a source span.
     */
    static constexpr size_t synthetic_position_ = static_cast<size_t>(-1);

    /**
     * @brief Half-open byte range in the expanded source.
     */
    size_t first_ = 0, last_ = 0;

    /**
     * @brief Original input byte range retained through optimization.
     */
    size_t origin_ = 0, limit_ = 0;

    /**
     * @brief Borrowed leaf spelling, operator or folded literal.
     */
    std::string_view text_;

protected:

    /**
     * @brief Bind a concrete syntax kind to the arena's storage.
     * @param kind Immutable syntax discriminant.
     * @param pool Storage that outlives the tree.
     */
    Node(Kind kind, std::pmr::memory_resource* pool) : kind_(kind), children_(pool) {
    }

private:

    friend class Arena;

    /**
     * @brief Arena registry index used to rebind provisional nodes without reallocating.
     */
    size_t slot_ = 0;

    /**
     * @brief Non-owning links maintained together by Append and Detach.
     */
    Node*                   parent_ = nullptr;
    std::pmr::vector<Node*> children_;
};

}

#endif
