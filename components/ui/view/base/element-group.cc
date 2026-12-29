/**
 * @file element-group.cc
 * @brief Keeps view parent ownership and Yoga's child list synchronized.
 */

#include "element-group.h"

#include "element-children.h"
#include "element-host.h"

#include <algorithm>
#include <vector>

namespace XOS::UI {

/**
 * @brief Detach this element from its parent. An externally retained element remains usable.
 * @return True if the operation succeeds.
 */
bool Element::Remove() {
    auto* group = dynamic_cast<ElementGroup*>(GetParent());
    return group && group->RemoveChild(*this) != nullptr;
}

/**
 * @brief Construct a Yoga container with no intrinsic measure callback.
 */
ElementGroup::ElementGroup() : ElementGroup(false) {
}

/**
 * @brief Construct an unmeasured container with optional frame preparation.
 * @param automaticFrame True to call the component's frame hook.
 */
ElementGroup::ElementGroup(bool automaticFrame) : Element(false, automaticFrame) {
}

/**
 * @brief Initialize a separate layout order before attaching logical children.
 */
void ElementGroup::EnableSparseChildLayout() {
    if (ReadChildren().empty()) {
        static_cast<void>(EditChildren());
        children_->layout_order_ = std::make_shared<const Children>();
    }
}

/**
 * @brief Exchange the compact Yoga order and clear geometry only for retiring branches.
 * @param children Unique direct children in layout order.
 */
void ElementGroup::SetLayoutChildren(std::span<const std::shared_ptr<Element>> children) {
    const auto previous = children_->layout_order_;
    if (std::ranges::equal(*previous, children)) {
        return;
    }
    auto next = std::make_shared<const Children>(children.begin(), children.end());
    if (next->empty()) {
        YGNodeRemoveAllChildren(node_);
    } else {
        std::vector<YGNodeRef> nodes;
        nodes.reserve(next->size());
        for (const auto& child : *next) {
            nodes.push_back(child->node_);
        }
        YGNodeSetChildren(node_, nodes.data(), nodes.size());
    }
    children_->layout_order_ = std::move(next);
    InvalidateChildStacking();
    for (const auto& child : *previous) {
        if (std::ranges::find(children, child) == children.end()) {
            child->ClearLayoutBounds();
        }
    }
    InvalidateAppearance();
}

/**
 * @brief Join ownership and layout trees after validating the new attachment.
 * @param child Detached view to retain.
 * @return True on success, false for a contradictory attachment.
 */
bool ElementGroup::AddChild(std::shared_ptr<Element> child) {
    return InsertChild(ReadChildren().size(), std::move(child));
}

/**
 * @brief Insert one detached child in the layout sequence and update sibling stacking.
 * @param index Insertion index.
 * @param child Shared detached view.
 * @return True on successful insertion.
 */
bool ElementGroup::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    if (index > ReadChildren().size() || !child || child->parent_ || child->host_) {
        return false;
    }

    /*
     * Check the ancestors before attaching so the tree cannot contain a cycle.
     */
    for (const Element* ancestor = this; ancestor; ancestor = ancestor->parent_) {
        if (ancestor == child.get()) {
            return false;
        }
    }

    auto&      children = EditChildren();
    const auto inserted = children.insert(children.begin() + index, std::move(child));
    auto&      attached = **inserted;
    if (!children_->layout_order_) {
        YGNodeInsertChild(node_, attached.node_, index);
    }
    attached.parent_       = this;
    attached.layout_valid_ = false;
    if (attached.NeedsParentBackdrop()) {
        RefreshBackdropInSubtree();
    }

    /*
     * Inherited state can start or stop a transition after the child's sources are attached.
     */
    ChangeFrameSources(attached.frame_sources_, true);
    attached.RefreshEnabled(IsEnabled());
    if (attached.z_index_ != 0) {
        ++indexed_children_;
    }
    attached.InvalidateAccessibilityTree();
    Invalidate();
    if (!attached.CanStartAnimation()) {
        attached.StopAnimationTree();
    }
    return true;
}

/**
 * @brief Move an existing child in place and keep Yoga order synchronized.
 * @param from Existing child index.
 * @param to Final index.
 * @return True if both positions are valid.
 */
bool ElementGroup::MoveChild(std::size_t from, std::size_t to) {
    const auto count = ReadChildren().size();
    if (from >= count || to >= count) {
        return false;
    }
    if (from != to) {
        auto& children = EditChildren();
        auto  child    = std::move(children[from]);
        children.erase(children.begin() + from);
        children.insert(children.begin() + to, child);
        if (!children_->layout_order_) {
            YGNodeRemoveChild(node_, child->node_);
            YGNodeInsertChild(node_, child->node_, to);
        }
        child->InvalidateAccessibilityTree();
        Invalidate();
    }
    return true;
}

/**
 * @brief Detach the same child from both tree representations.
 * @param child Direct child to detach.
 * @return The detached view, or null if there is no matching child.
 */
std::shared_ptr<Element> ElementGroup::RemoveChild(const Element& child) {
    const auto current = ReadChildren();
    const auto found   = std::find_if(current.begin(), current.end(), [&](const auto& candidate) {
        return candidate.get() == &child;
    });
    if (found == current.end()) {
        return {};
    }
    const auto host     = GetElementHost();
    const auto index    = found - current.begin();
    auto&      children = EditChildren();
    auto       detached = std::move(children[index]);
    if (detached->z_index_ != 0) {
        --indexed_children_;
    }
    if (!children_->layout_order_) {
        YGNodeRemoveChild(node_, detached->node_);
    }
    ChangeFrameSources(detached->frame_sources_, false);
    detached->InvalidateAccessibilityTree();
    detached->parent_ = nullptr;
    detached->RefreshEnabled(true);
    detached->available_.reset();
    detached->SetPresented(true);
    children.erase(children.begin() + index);
    if (const auto& layout = children_->layout_order_;
        layout && std::ranges::find(*layout, detached) != layout->end()) {
        auto remaining = *layout;
        std::erase(remaining, detached);
        SetLayoutChildren(remaining);
    }
    if (detached->NeedsParentBackdrop()) {
        RefreshBackdropInSubtree();
    }
    Invalidate();
    detached->StopAnimationTree();
    if (host) {
        /*
         * Input cancellation can edit this container again, so publish the detached tree first.
         */
        host->RetireSubtreeInput(*detached);
    }
    return detached;
}

/**
 * @brief Apply a container's page selection to one of its own children.
 * @param child Direct child to show or hide.
 * @param presented True to present the child.
 */
void ElementGroup::SetChildPresented(Element& child, bool presented) noexcept {
    if (child.parent_ == this) {
        child.SetPresented(presented);
    }
}

/**
 * @brief Retire cached drawing after a container changes a direct child's content.
 * @param child Direct child whose painted content changed.
 */
void ElementGroup::MarkChildPaintDirty(Element& child) noexcept {
    if (child.parent_ == this) {
        child.MarkPaintDirty();
    }
}

/**
 * @brief Query the current child order without copying ownership.
 * @return Borrowed child span.
 */
std::span<const std::shared_ptr<Element>> ElementGroup::GetChildren() const noexcept {
    return ReadChildren();
}

/**
 * @brief Search the subtree depth-first in child insertion order.
 * @param id Declarative identity to find.
 * @return Shared matching descendant, or null.
 */
std::shared_ptr<Element> ElementGroup::FindViewById(std::string_view id) const {
    if (id.empty()) {
        return {};
    }
    for (const auto& view : ReadChildren()) {
        if (view->GetId() == id) {
            return view;
        }
        if (const auto* group = dynamic_cast<const ElementGroup*>(view.get())) {
            if (auto nested = group->FindViewById(id)) {
                return nested;
            }
        }
    }
    return {};
}

}
