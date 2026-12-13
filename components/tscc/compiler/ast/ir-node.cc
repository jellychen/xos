/**
 * @file ir-node.cc
 * @brief Maintain the bidirectional edges of a syntax tree.
 */

#include "ir-node.h"
#include "../compiler-strings.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::TSCC {

/**
 * @brief Validate structural invariants before publishing a child link.
 * @param child Detached node from the same allocation domain.
 * @throws std::logic_error If this attachment would produce a shared or cyclic tree.
 */
void Node::Append(Node& child) {
    if (child.parent_ || children_.get_allocator() != child.children_.get_allocator()) {
        throw std::logic_error(Strings::kInvalidChild);
    }

    /*
     * Only ancestors can introduce a cycle. Update the reverse link after vector growth
     * succeeds so a failed allocation leaves both nodes unchanged.
     */
    for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
        if (ancestor == &child) {
            throw std::logic_error(Strings::kCycle);
        }
    }

    children_.push_back(&child);
    child.parent_ = this;
}

/**
 * @brief Attach a reparsed child in the order defined by the grammar.
 * @param index Destination position including the end of the list.
 * @param child Detached node in this allocation domain.
 * @throws std::logic_error For an invalid index, owner or cycle.
 */
void Node::Insert(size_t index, Node& child) {
    if (index > children_.size()) {
        throw std::logic_error(Strings::kInvalidChild);
    }
    Append(child);
    std::rotate(children_.begin() + index, children_.end() - 1, children_.end());
}

/**
 * @brief Unlink a child without destroying the detached subtree.
 * @param index Position in traversal order.
 * @return Borrowed child or null when no such position exists.
 */
Node* Node::Detach(size_t index) noexcept {
    if (index >= children_.size()) {
        return nullptr;
    }

    /*
     * The arena owns the subtree even after its link is erased.
     */
    auto* child = children_[index];
    children_.erase(children_.begin() + index);
    child->parent_ = nullptr;
    return child;
}

/**
 * @brief Preserve all provenance when replacing a syntax form.
 * @param source Existing node whose spelling and ranges are borrowed.
 */
void Node::CopySource(const Node& source) noexcept {
    has_initializer_ = source.has_initializer_;
    unconditional_   = source.unconditional_;
    never_enters_    = source.never_enters_;
    has_increment_   = source.has_increment_;
    flags_           = source.flags_;
    pos_             = source.pos_;
    start_           = source.start_;
    end_             = source.end_;
    first_           = source.first_;
    last_            = source.last_;
    origin_          = source.origin_;
    limit_           = source.limit_;
    text_            = source.text_;
}

}
