/**
 * @file view-group.cc
 * @brief DOM-style operations on layer ownership and paint order.
 */

#include "view-group.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Move a detached group while keeping each child's identity.
 * @param other Detached source group.
 */
ViewGroup::ViewGroup(ViewGroup&& other)
    : View(std::move(other)), children_(std::move(other.children_)) {
    RelinkChildren();
}

/**
 * @brief Move a detached group and detach the destination's old children.
 * @param other Detached source group.
 * @return This group after taking over the source children.
 */
ViewGroup& ViewGroup::operator=(ViewGroup&& other) {
    if (this != &other) {
        View::operator=(std::move(other));
        Clear();
        children_ = std::move(other.children_);
        RelinkChildren();
    }
    return *this;
}

/**
 * @brief Release children after invalidating their parent observers.
 */
ViewGroup::~ViewGroup() {
    Clear();
}

/**
 * @brief Publish this group's address to children retained through a group move.
 */
void ViewGroup::RelinkChildren() noexcept {
    for (const auto& child : children_) {
        child->parent_ = this;
    }
}

/**
 * @brief Preserve the unique ownership transfer overload for existing callers.
 * @param child Exclusive owner of a detached View.
 * @return Reference to the inserted View.
 */
View& ViewGroup::Add(std::unique_ptr<View> child) {
    return *AppendChild(std::shared_ptr<View>{std::move(child)});
}

/**
 * @brief Attach a View above all existing siblings.
 * @param child Shared handle to the View.
 * @return Owner of the inserted View.
 */
std::shared_ptr<View> ViewGroup::AppendChild(std::shared_ptr<View> child) {
    return InsertBefore(std::move(child), nullptr);
}

/**
 * @brief Reparent a borrowed child that is owned by another group.
 * @param child Existing group child.
 * @return Owner that keeps the child alive following the move.
 */
std::shared_ptr<View> ViewGroup::AppendChild(View& child) {
    return AppendChild(RetainAttached(child));
}

/**
 * @brief Move an existing child before a sibling using its group ownership.
 * @param child Borrowed View attached to a group.
 * @param before Direct sibling or null to append.
 * @return Owner of the inserted View.
 */
std::shared_ptr<View> ViewGroup::InsertBefore(View& child, const View* before) {
    return InsertBefore(RetainAttached(child), before);
}

/**
 * @brief Read the group-owned handle without creating another owner for the same raw pointer.
 * @param child View whose group currently keeps it alive.
 * @return Shared handle within that group's original control block.
 */
std::shared_ptr<View> ViewGroup::RetainAttached(View& child) {
    if (const auto* group = dynamic_cast<const ViewGroup*>(child.parent_)) {
        return *group->ChildEntry(&child);
    }
    throw std::invalid_argument("A detached View needs an owning handle");
}

/**
 * @brief Insert a View by identity while preserving its retained backing and layout configuration.
 * @param child Shared View to attach.
 * @param before Direct child at the insertion point, or null to append.
 * @return Inserted View and its existing identity.
 */
std::shared_ptr<View> ViewGroup::InsertBefore(std::shared_ptr<View> child, const View* before) {
    if (!child || child->Contains(*this)) {
        throw std::invalid_argument("View child is empty or would create a cycle");
    }
    const auto slot = before ? ChildEntry(before) : children_.cend();
    if (before && slot == children_.cend()) {
        throw std::invalid_argument("View reference must be a direct child");
    }
    if (child.get() == before) {
        return child;
    }
    auto* previous = dynamic_cast<ViewGroup*>(child->parent_);
    if (child->parent_ && !previous) {
        throw std::invalid_argument("A transition endpoint cannot be reparented");
    }
    if (previous == this) {
        // Reordering only moves handles. The compositor continues to see the same View identity.
        const auto from = children_.begin() + (ChildEntry(child.get()) - children_.cbegin());
        const auto to   = children_.begin() + (slot - children_.cbegin());
        if (from < to) {
            std::rotate(from, from + 1, to);
        } else {
            std::rotate(to, from, from + 1);
        }
        return child;
    }

    // Insert before detaching so a failed allocation cannot orphan an existing layer.
    children_.insert(slot, child);
    if (previous) {
        previous->Remove(*child);
    }
    child->parent_ = this;
    return child;
}

/**
 * @brief Replace a direct child after validating placement of the new owner.
 * @param replacement View inserted in the removed child's position.
 * @param child Direct child to remove.
 * @return Removed owner or the unchanged owner for self replacement.
 */
std::shared_ptr<View> ViewGroup::ReplaceChild(
    std::shared_ptr<View> replacement,
    const View&           child) {
    const auto inserted = InsertBefore(std::move(replacement), &child);
    return inserted.get() == &child ? inserted : RemoveChild(child);
}

/**
 * @brief Transfer one direct child to the caller.
 * @param child View to detach.
 * @return Retained detached View.
 */
std::shared_ptr<View> ViewGroup::RemoveChild(const View& child) {
    const auto entry = ChildEntry(&child);
    if (entry == children_.cend()) {
        throw std::invalid_argument("View is not a direct child");
    }
    return DetachChild(entry);
}

/**
 * @brief Remove one direct child if present.
 * @param child View whose group membership should end.
 * @return True when this group owned the requested View.
 */
bool ViewGroup::Remove(const View& child) noexcept {
    const auto entry = ChildEntry(&child);
    if (entry == children_.cend()) {
        return false;
    }
    DetachChild(entry);
    return true;
}

/**
 * @brief Locate the direct child at a specific address.
 * @param child Address used for lookup.
 * @return Iterator at a matching child or at the end.
 */
std::vector<std::shared_ptr<View>>::const_iterator ViewGroup::ChildEntry(
    const View* child) const noexcept {
    return std::ranges::find(children_, child, &std::shared_ptr<View>::get);
}

/**
 * @brief Clear a child's parent observer and erase the group's retained ownership.
 * @param entry Valid child entry.
 * @return Detached View retaining its backing identity.
 */
std::shared_ptr<View> ViewGroup::DetachChild(
    std::vector<std::shared_ptr<View>>::const_iterator entry) noexcept {
    auto child     = *entry;
    child->parent_ = nullptr;
    children_.erase(entry);
    return child;
}

/**
 * @brief Detach all children while allowing application-owned handles to keep them alive.
 */
void ViewGroup::Clear() noexcept {
    for (const auto& child : children_) {
        child->parent_ = nullptr;
    }
    children_.clear();
}

}  // namespace XOS::Nerion
