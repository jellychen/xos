/**
 * @file object-3d.cc
 * @brief Shared ownership and DOM-style edits of the scene node hierarchy.
 */

#include "object-3d.h"
#include "object-transform.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <cmath>

#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Create a scene node with a stable process-local creation order.
 */
Object3D::Object3D() noexcept
    : id_([] {
          // Allocation threads need unique IDs. No other object state is published here.
          static std::atomic<std::uint64_t> nextId{};
          return nextId.fetch_add(1, std::memory_order_relaxed);
      }()) {
}

/**
 * @brief Invalidate child parent links before shared references to child nodes are released.
 */
Object3D::~Object3D() {
    for (const auto& child : children_) {
        child->parent_ = nullptr;
    }
}

/**
 * @brief Resolve the object's local origin for picking and other world queries.
 * @return World-space position of the object's origin.
 */
Vec3 Object3D::WorldPosition() const {
    return LocalToWorld({});
}

/**
 * @brief Transform a point from this node's local coordinates to world space.
 * @param point Authored local point.
 * @return World position after including every ancestor.
 */
Vec3 Object3D::LocalToWorld(Vec3 point) const {
    const auto world = Detail::WorldTransform(*this) * glm::vec4{point.x_, point.y_, point.z_, 1};
    return {world.x, world.y, world.z};
}

/**
 * @brief Recover a local coordinate from the node's current world transform.
 * @param point Finite point in world units.
 * @return Point in local coordinates.
 */
Vec3 Object3D::WorldToLocal(Vec3 point) const {
    const auto world       = Detail::WorldTransform(*this);
    const auto determinant = glm::determinant(glm::mat3{world});
    if (determinant == 0 || !std::isfinite(determinant)) {
        throw std::invalid_argument("A singular world transform cannot convert coordinates");
    }
    const auto local = glm::inverse(world) * glm::vec4{point.x_, point.y_, point.z_, 1};
    return {local.x, local.y, local.z};
}

/**
 * @brief Store a node's local factor for the next scene traversal.
 * @param opacity Finite opacity in [0, 1].
 * @throws std::invalid_argument If the value is outside the supported range.
 */
void Object3D::SetOpacity(float opacity) {
    // A finite, normalized factor keeps the accumulated value valid at every tree depth.
    if (!(opacity >= 0.0f && opacity <= 1.0f)) {
        throw std::invalid_argument("Object3D opacity must be between zero and one");
    }
    opacity_ = opacity;
}

/**
 * @brief Fit the collider at registration so parent scale is already available.
 * @param options Validated motion, material and filtering settings for this element.
 */
void Object3D::SetPhysics(const RigidBodyOptions& options) {
    SetPhysics(Collider::AutoBox(), options);
}

/**
 * @brief Register a stationary obstacle with automatically measured bounds.
 */
void Object3D::SetStaticPhysics() {
    SetPhysics({.motion_ = RigidBodyOptions::Motion::STATIC});
}

/**
 * @brief Keep the complete configuration while the node is out of the simulation.
 * @param enabled Create defaults on first use or restore a previously configured body.
 */
void Object3D::SetPhysicsEnabled(bool enabled) {
    if (!physics_) {
        if (enabled) {
            SetPhysics();
        }
        return;
    }
    if (physics_->enabled_ != enabled) {
        physics_->enabled_ = enabled;
        MarkPhysicsChanged();
    }
}

/**
 * @brief Author a centered collider and body settings for this node.
 * @details A Scene-owned world reconciles edits before stepping or querying. With a standalone
 * world, call PhysicsWorld::SyncScene after editing properties or scene membership.
 * @param collider Shape with dimensions in world units.
 * @param options Motion, material, and collision-filter settings.
 */
void Object3D::SetPhysics(const Collider& collider, const RigidBodyOptions& options) {
    options.Validate();
    const PhysicsBodyProperties properties{collider, options};
    if (physics_) {
        if (*physics_ == properties) {
            return;
        }
        *physics_ = properties;
    } else {
        physics_ = std::make_unique<PhysicsBodyProperties>(properties);
    }
    MarkPhysicsChanged();
}

/**
 * @brief Remove the authored body. The next SyncScene detaches it from Jolt.
 */
void Object3D::ClearPhysics() noexcept {
    if (physics_) {
        physics_.reset();
        MarkPhysicsChanged();
    }
}

/**
 * @brief Invalidate the cached authored-body registration in each owning scene.
 */
void Object3D::MarkPhysicsChanged() noexcept {
    // Walk only the ancestors so unchanged rendered subtrees need no physics scan each tick.
    for (auto* node = this; node; node = node->parent_) {
        ++node->physics_revision_;
    }
}

/**
 * @brief Preserve the existing Add behavior when called on an already attached child.
 * @param child Shared node to attach with its local transform unchanged.
 */
void Object3D::Add(std::shared_ptr<Object3D> child) {
    if (!child || child->parent_ != this) {
        AppendChild(std::move(child));
    }
}

/**
 * @brief Append a scene node using the common DOM insertion path.
 * @param child Shared node to insert at the end of the list.
 * @return Owner retained after insertion.
 */
std::shared_ptr<Object3D> Object3D::AppendChild(std::shared_ptr<Object3D> child) {
    return InsertBefore(std::move(child), nullptr);
}

/**
 * @brief Reorder or adopt a node without interrupting its local transform or assets.
 * @param child Owned node to insert.
 * @param before Optional direct child marking the insertion point.
 * @return Child after it has attached to this node.
 */
std::shared_ptr<Object3D> Object3D::InsertBefore(
    std::shared_ptr<Object3D> child,
    const Object3D*           before) {
    if (!child || child->Contains(*this)) {
        throw std::invalid_argument("Scene child is empty or would create a cycle");
    }
    const auto slot = before ? ChildEntry(before) : children_.cend();
    if (before && slot == children_.cend()) {
        throw std::invalid_argument("Scene reference node must be a direct child");
    }
    if (child.get() == before) {
        return child;
    }

    // Reordering uses the original slot and its same control block. In particular it preserves
    // specialized parent bookkeeping such as LOD membership.
    if (child->parent_ == this) {
        const auto current = ChildEntry(child.get()) - children_.cbegin();
        const auto target  = slot - children_.cbegin();
        const auto from    = children_.begin() + current;
        const auto to      = children_.begin() + target;
        if (from < to) {
            std::rotate(from, from + 1, to);
        } else {
            std::rotate(to, from, from + 1);
        }
        return child;
    }

    // Acquire the new parent's ownership first. If allocation fails, the old tree stays valid.
    children_.insert(slot, child);
    if (child->parent_) {
        child->parent_->Remove(*child);
    }
    child->parent_ = this;
    if (child->physics_revision_ != 0) {
        MarkPhysicsChanged();
    }
    return child;
}

/**
 * @brief Replace a direct child after validating and inserting its replacement.
 * @param replacement Node to insert in the old position.
 * @param child Direct child to remove.
 * @return The old subtree, or the same unchanged node for self replacement.
 */
std::shared_ptr<Object3D> Object3D::ReplaceChild(
    std::shared_ptr<Object3D> replacement,
    const Object3D&           child) {
    const auto inserted = InsertBefore(std::move(replacement), &child);
    return inserted.get() == &child ? inserted : RemoveChild(child);
}

/**
 * @brief Remove a direct child while returning its ownership to the caller.
 * @param child Direct child identified by address.
 * @return Owner retaining the detached subtree.
 */
std::shared_ptr<Object3D> Object3D::RemoveChild(const Object3D& child) {
    const auto entry = ChildEntry(&child);
    if (entry == children_.cend()) {
        throw std::invalid_argument("Scene node is not a direct child");
    }
    return DetachChild(entry);
}

/**
 * @brief Preserve the legacy boolean removal path for existing scene callers.
 * @param child Direct child to remove when present.
 * @return True when this parent owned the child.
 */
bool Object3D::Remove(const Object3D& child) noexcept {
    const auto entry = ChildEntry(&child);
    if (entry == children_.cend()) {
        return false;
    }
    DetachChild(entry);
    return true;
}

/**
 * @brief Detach from the current parent without requiring it at the call site.
 */
void Object3D::Remove() noexcept {
    if (parent_) {
        parent_->Remove(*this);
    }
}

/**
 * @brief Locate a direct child in the authored order.
 * @param child Address of the requested child.
 * @return Iterator at the child or the end of the child list.
 */
std::vector<std::shared_ptr<Object3D>>::const_iterator Object3D::ChildEntry(
    const Object3D* child) const noexcept {
    return std::ranges::find(children_, child, &std::shared_ptr<Object3D>::get);
}

/**
 * @brief Clear the observer link and notify the old parent before releasing its ownership.
 * @param entry Valid direct child entry in the current list.
 * @return The detached child, held alive independently.
 */
std::shared_ptr<Object3D> Object3D::DetachChild(
    std::vector<std::shared_ptr<Object3D>>::const_iterator entry) noexcept {
    auto child = *entry;
    if (child->physics_revision_ != 0) {
        MarkPhysicsChanged();
    }
    child->parent_ = nullptr;
    OnChildRemoved(*child);
    children_.erase(entry);
    return child;
}

/**
 * @brief Follow parent links to test containment, including equality.
 * @param node Tree node whose ancestor chain is inspected.
 * @return True if this node owns the candidate transitively or is the candidate itself.
 */
bool Object3D::Contains(const Object3D& node) const noexcept {
    for (auto* ancestor = &node; ancestor; ancestor = ancestor->parent_) {
        if (ancestor == this) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Borrow the direct preceding sibling using the current parent's order.
 * @return Preceding sibling or null at the start of the list.
 */
Object3D* Object3D::PreviousSibling() const noexcept {
    if (!parent_) {
        return nullptr;
    }
    const auto entry = parent_->ChildEntry(this);
    return entry == parent_->children_.cbegin() ? nullptr : (entry - 1)->get();
}

/**
 * @brief Borrow the direct next sibling using the current parent's order.
 * @return Next sibling or null at the end of the list.
 */
Object3D* Object3D::NextSibling() const noexcept {
    if (!parent_) {
        return nullptr;
    }
    const auto entry = parent_->ChildEntry(this) + 1;
    return entry == parent_->children_.cend() ? nullptr : entry->get();
}

/**
 * @brief Ordinary scene nodes keep no additional child-specific metadata.
 * @param child Detached object, unused for an ordinary scene node.
 */
void Object3D::OnChildRemoved(const Object3D&) noexcept {
}

/**
 * @brief Reuse the const lookup because it does not mutate the scene.
 * @param wanted Requested value or state used for matching.
 * @return Borrowed matching object, or null if no object has that name.
 */
Object3D* Object3D::GetObjectByName(std::string_view wanted) noexcept {
    return const_cast<Object3D*>(std::as_const(*this).GetObjectByName(wanted));
}

/**
 * @brief Search depth first, respecting insertion order when names are repeated.
 * @param wanted Requested value or state used for matching.
 * @return Borrowed matching object, or null if no object has that name.
 */
const Object3D* Object3D::GetObjectByName(std::string_view wanted) const noexcept {
    if (name_ == wanted) {
        return this;
    }
    for (const auto& child : children_) {
        if (const auto* result = std::as_const(*child).GetObjectByName(wanted)) {
            return result;
        }
    }
    return nullptr;
}

}  // namespace XOS::Nerion
