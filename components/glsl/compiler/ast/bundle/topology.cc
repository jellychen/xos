/**
 * @file topology.cc
 * @brief Validates and reconstructs AST topology in linear time.
 */

#include "topology.h"
#include "../ir-node.h"
#include <unordered_map>

namespace GLSL {

/**
 * @brief Appends one checked list edge; whole-graph cycle checks are deferred.
 * @param parent Node receiving the edge.
 * @param child Detached entry.
 * @param role Serialized edge role.
 * @return True when the edge is locally valid.
 */
bool AstBundleTopology::Append(IrNode& parent, IrNode& child, IrChildRole role) noexcept {
    if (child.parent_ != nullptr || child.sibling_ != nullptr ||
        !parent.AcceptsChild(child.GetTarget(), role) ||
        (role != IrChildRole::SEQUENCE && parent.last_child_ != nullptr &&
         parent.last_child_->role_ >= role)) {
        return false;
    }

    if (parent.last_child_ == nullptr) {
        parent.child_ = &child;
    } else {
        parent.last_child_->sibling_ = &child;
    }

    parent.last_child_ = &child;
    child.parent_      = &parent;
    child.role_        = role;
    return true;
}

/**
 * @brief Sorts the graph by incoming edge counts, then propagates occurrence flags in reverse.
 * @param nodes All semantic nodes allocated by the reader.
 * @param resource Temporary storage released after loading.
 * @return True if no edges form a cycle.
 */
bool AstBundleTopology::Finish(
    const std::pmr::vector<IrNode*>& nodes,
    std::pmr::memory_resource*       resource) {
    std::pmr::unordered_map<const IrNode*, std::size_t> incoming(resource);
    incoming.reserve(nodes.size());
    for (const auto* node : nodes) {
        incoming.emplace(node, 0);
    }

    for (const auto* node : nodes) {
        for (auto* edge = node->child_; edge != nullptr; edge = edge->sibling_) {
            if (const auto* target = edge->GetTarget(); target != nullptr) {
                ++incoming.at(target);
            }
        }
    }

    std::pmr::vector<IrNode*> ordered(resource);
    ordered.reserve(nodes.size());
    for (auto* node : nodes) {
        if (incoming.at(node) == 0) {
            ordered.push_back(node);
        }
    }

    for (std::size_t i = 0; i < ordered.size(); ++i) {
        for (auto* edge = ordered[i]->child_; edge != nullptr; edge = edge->sibling_) {
            if (auto* target = edge->GetTarget(); target != nullptr && --incoming.at(target) == 0) {
                ordered.push_back(target);
            }
        }
    }

    if (ordered.size() != nodes.size()) {
        return false;
    }

    for (auto i = ordered.rbegin(); i != ordered.rend(); ++i) {
        auto* node = *i;
        for (auto* edge = node->child_; edge != nullptr; edge = edge->sibling_) {
            const auto* target = edge->GetTarget();
            if (target != nullptr && (target != edge || target->may_have_shared_children_)) {
                node->may_have_shared_children_ = true;
                break;
            }
        }
    }
    return true;
}

}
