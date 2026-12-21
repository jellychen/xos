/**
 * @file object-3d.h
 * @brief Node whose parent owns its children. Edit the scene on the submission thread between
 * frames.
 */

#ifndef NXR_RENDER_SCENE_OBJECT_3D_H
#define NXR_RENDER_SCENE_OBJECT_3D_H

#include "../core/color.h"
#include "../core/vec3.h"
#include "../physics/physics-body-properties.h"
#include "layers.h"
#include "material-attributes.h"

#include "object-outline.h"

#include <glm/mat4x4.hpp>
#include <glm/gtc/quaternion.hpp>

#include <any>
#include <array>
#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Node whose parent owns its children. Edit the scene on the submission thread between
 * frames.
 */
class Object3D {
public:

    /**
     * @brief Construct a detached node with an identity transform.
     */
    Object3D() noexcept;

    /**
     * @brief Detach any children that outlive this node through their own shared references.
     */
    virtual ~Object3D();

    /**
     * @brief Disallows duplicating ownership of a scene node with an existing parent and child
     * graph.
     */
    Object3D(const Object3D&) = delete;

    /**
     * @brief Disallows replacing a scene node with an existing parent and child graph by copy.
     */
    Object3D& operator=(const Object3D&) = delete;

    /**
     * @brief Attach or reparent a node, preserving its local transform. Invalid cycles throw.
     * @param child Node to attach or reparent.
     */
    void Add(std::shared_ptr<Object3D> child);

    /**
     * @brief Visit this node and every descendant in depth-first insertion order.
     * @tparam Visitor Callable accepting Object3D&.
     * @param visitor May edit properties. Keep the hierarchy unchanged during traversal.
     */
    template <typename Visitor>
    void Traverse(Visitor&& visitor) {
        VisitSubtree(visitor, false);
    }

    /**
     * @brief Visit visible objects, skipping a hidden node and all its descendants.
     * @tparam Visitor Callable accepting Object3D&.
     * @param visitor May edit properties. Keep the hierarchy unchanged during traversal.
     */
    template <typename Visitor>
    void TraverseVisible(Visitor&& visitor) {
        VisitSubtree(visitor, true);
    }

    /**
     * @brief Append a node to the end of this parent's child list, reparenting it if needed.
     * @param child Owned node to append. Its local transform is preserved.
     * @return The inserted child, retained independently of its membership.
     * @throws std::invalid_argument If the node is empty or its adoption would create a cycle.
     */
    std::shared_ptr<Object3D> AppendChild(std::shared_ptr<Object3D> child);

    /**
     * @brief Insert or move an owned node before a direct child.
     * @param child Owned node to insert or move.
     * @param before Direct sibling before which to insert, or null to append.
     * @return The inserted child.
     * @throws std::invalid_argument If the child is empty, the sibling is foreign or a cycle forms.
     */
    std::shared_ptr<Object3D> InsertBefore(std::shared_ptr<Object3D> child, const Object3D* before);

    /**
     * @brief Replace a direct child in its current position.
     * @param replacement Owned node inserted in the old position.
     * @param child Direct child to replace.
     * @return The former child. Passing the same object keeps it attached.
     * @throws std::invalid_argument If either node cannot take part in the replacement.
     */
    std::shared_ptr<Object3D> ReplaceChild(
        std::shared_ptr<Object3D> replacement,
        const Object3D&           child);

    /**
     * @brief Detach a direct child and keep it alive in the returned owner.
     * @param child Direct child to remove.
     * @return Removed subtree, ready to reattach elsewhere or release.
     * @throws std::invalid_argument If the node is not a direct child.
     */
    std::shared_ptr<Object3D> RemoveChild(const Object3D& child);

    /**
     * @brief Detach this node from its parent. A detached node needs no action.
     * @details Hold a shared handle across the call when continuing to use the node.
     */
    void Remove() noexcept;

    /**
     * @brief Test whether this node contains another node, including itself.
     * @param node Candidate node in the potentially shared tree.
     * @return True when the candidate reaches this node through its parent chain.
     */
    [[nodiscard]] bool Contains(const Object3D& node) const noexcept;

    /**
     * @brief Borrow the first direct child in tree order, or null when empty.
     */
    [[nodiscard]] Object3D* FirstChild() const noexcept {
        return children_.empty() ? nullptr : children_.front().get();
    }

    /**
     * @brief Borrow the last direct child in tree order, or null when empty.
     */
    [[nodiscard]] Object3D* LastChild() const noexcept {
        return children_.empty() ? nullptr : children_.back().get();
    }

    /**
     * @brief Borrow the adjacent child before this node, or null when absent.
     */
    [[nodiscard]] Object3D* PreviousSibling() const noexcept;

    /**
     * @brief Borrow the adjacent child after this node, or null when absent.
     */
    [[nodiscard]] Object3D* NextSibling() const noexcept;

    /**
     * @brief Construct and attach a node, for example scene.CreateChild<Mesh>(Geometry::Box()).
     * @tparam T Concrete scene node type.
     * @param args Constructor arguments forwarded to the new node.
     * @return Typed owner that also keeps the node alive if it is later removed from the scene.
     */
    template <std::derived_from<Object3D> T, class... Args>
        requires std::constructible_from<T, Args...>
    std::shared_ptr<T> CreateChild(Args&&... args) {
        // Construct first so a failing node constructor leaves the tree unchanged.
        auto child = std::make_shared<T>(std::forward<Args>(args)...);
        Add(child);
        return child;
    }

    /**
     * @brief Detach an immediate child and return whether it was present.
     * @param child Immediate child to detach.
     * @return Whether the child was present.
     */
    bool Remove(const Object3D& child) noexcept;

    /**
     * @brief Borrow the current parent, or receive null for a detached node.
     */
    [[nodiscard]] Object3D* Parent() const noexcept {
        return parent_;
    }

    /**
     * @brief Borrow the current scene parent using the DOM-style View terminology.
     * @return Parent node, or null if detached.
     */
    [[nodiscard]] Object3D* ParentNode() const noexcept {
        return Parent();
    }

    /**
     * @brief Borrow the insertion-ordered children until the next edit to this node.
     */
    [[nodiscard]] std::span<const std::shared_ptr<Object3D>> Children() const noexcept {
        return children_;
    }

    /**
     * @brief Find the first matching name in this subtree, including this node.
     * @param wanted Exact name to look up.
     * @return First matching node, or nullptr.
     */
    [[nodiscard]] Object3D* GetObjectByName(std::string_view wanted) noexcept;

    /**
     * @brief Find the first matching name while retaining const access.
     * @param wanted Exact name to look up.
     * @return First matching const node, or nullptr.
     */
    [[nodiscard]] const Object3D* GetObjectByName(std::string_view wanted) const noexcept;

    /**
     * @brief Report the node's origin in world space after all ancestor transforms.
     * @return World-space origin.
     */
    [[nodiscard]] Vec3 WorldPosition() const;

    /**
     * @brief Resolve the local transform and all ancestors as a column-major GLM matrix.
     * @return Matrix mapping local points to right-handed world space.
     */
    [[nodiscard]] glm::mat4 WorldMatrix() const;

    /**
     * @brief Set an explicit local matrix, overriding the current translation, rotation and scale.
     * @param matrix Column-major local-to-parent transform. Reset matrix_ to resume TRS.
     */
    void SetMatrix(const glm::mat4& matrix) noexcept;

    /**
     * @brief Supply a rotation in GLM order while retaining the scene's XYZW storage.
     * @param rotation Unit quaternion. A matrix override still takes priority.
     */
    void SetQuaternion(glm::quat rotation) noexcept {
        quaternion_ = {rotation.x, rotation.y, rotation.z, rotation.w};
    }

    /**
     * @brief Apply the current node-to-world transform to a point.
     * @param point Position in this node's local coordinates.
     * @return World-space position.
     */
    [[nodiscard]] Vec3 LocalToWorld(Vec3 point) const;

    /**
     * @brief Apply the inverse of the current node-to-world transform.
     * @param point Position in world coordinates.
     * @return Position in this node's local coordinates.
     * @throws std::invalid_argument If the transform is singular.
     */
    [[nodiscard]] Vec3 WorldToLocal(Vec3 point) const;

    /**
     * @brief Set opacity for this node's mesh and all meshes below it.
     * @details Use 0 to hide the meshes, 0.5f to fade them, and 1 to use their authored opacity.
     * The factor multiplies ancestor and material opacity on the next scene render.
     * @param opacity Finite opacity in [0, 1].
     * @throws std::invalid_argument If the value is outside the supported range.
     */
    void SetOpacity(float opacity);

    /**
     * @brief Read the local opacity set on this node.
     * @return The factor before multiplication by ancestors or materials.
     */
    [[nodiscard]] float Opacity() const noexcept {
        return opacity_;
    }

    /**
     * @brief Read the stable creation identifier used when draw sort keys tie.
     * @return Process-local identifier that remains stable across reparenting.
     */
    [[nodiscard]] std::uint64_t Id() const noexcept {
        return id_;
    }

    /**
     * @brief Author a centered collider and body settings for this node.
     * @details A Scene-owned world reconciles edits before stepping or querying. With a standalone
     * world, call PhysicsWorld::SyncScene after editing properties or scene membership.
     * @param collider Shape with dimensions in world units.
     * @param options Motion, material, and collision-filter settings.
     */
    void SetPhysics(const Collider& collider, const RigidBodyOptions& options = {});

    /**
     * @brief Remove the authored body. The next SyncScene detaches it from Bullet.
     */
    void ClearPhysics() noexcept;

    /**
     * @brief Borrow this node's configuration, or receive null when it has no authored body.
     */
    [[nodiscard]] const PhysicsBodyProperties* GetPhysics() const noexcept {
        return physics_.get();
    }

    /**
     * @brief Optional, nonunique name for lookup.
     */
    std::string name_;

    /**
     * @brief Linear display RGBA read explicitly by Object Info in a shader graph.
     */
    Color object_color_{1, 1, 1, 1};

    /**
     * @brief Named shader inputs. On a Scene these also supply the active view layer.
     */
    MaterialAttributes attributes_;

    /**
     * @brief Object Info pass index, independent of sorting and picking identity.
     */
    unsigned pass_index_{};

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};

    /**
     * @brief Optional Sobel outline for this node's own rendered geometry.
     * @details Children keep independent settings. Only rendered nodes enter the silhouette.
     * Other objects remain outside the mask, so they do not occlude this overlay. A sprite
     * uses its solid quad, while Gaussian splats have no solid silhouette.
     * @code
     * mesh->outline_ = ObjectOutline{.width_ = 2, .color_ = {0.1f, 0.6f, 1, 1}};
     * mesh->outline_.reset();
     * @endcode
     */
    std::optional<ObjectOutline> outline_;

    /**
     * @brief Translation in parent coordinates.
     */
    Vec3 position_;

    /**
     * @brief Euler XYZ rotation, expressed in radians.
     */
    Vec3 rotation_;

    /**
     * @brief Optional XYZW quaternion used for rotation. Clear it to resume Euler rotation.
     */
    std::optional<std::array<float, 4>> quaternion_;

    /**
     * @brief Optional column-major local transform. When present it replaces translation, rotation
     * and scale.
     */
    std::optional<std::array<float, 16>> matrix_;

    /**
     * @brief Scale along the three local axes.
     */
    Vec3 scale_{1, 1, 1};

    /**
     * @brief Whether this node and its descendants enter the frame.
     */
    bool visible_{true};

    /**
     * @brief Allow the renderer to reject this node's rigid triangle bounds outside the camera.
     * @details Children, deformations and contributions to off-camera lighting are independent.
     */
    bool frustum_culled_{true};

    /**
     * @brief Camera membership of this node alone. Children have independent masks.
     */
    Layers layers_;

    /**
     * @brief Priority within the current opaque, transmissive or blended queue.
     * @details Lower values draw first. On a Group this supplies the primary sort key
     * inherited by its descendants until another Group on the camera's layers supplies
     * its own value. NaN uses the default priority of zero.
     */
    float render_order_{};

    /**
     * @brief Cast a shadow as a mesh, or render shadow maps as a punctual light.
     */
    bool cast_shadow_{};

    /**
     * @brief Allow shadows to attenuate this mesh's direct lighting.
     */
    bool receive_shadow_{};

private:

    /**
     * @brief Walk in preorder with an explicit stack to avoid one call frame per object.
     * @tparam Visitor Callable borrowing the current node for one invocation.
     * @param visitor Action on objects passing the visibility test.
     * @param visibleOnly Whether hidden parents suppress entire subtrees.
     */
    template <typename Visitor>
    void VisitSubtree(Visitor& visitor, bool visibleOnly) {
        std::vector<Object3D*> pending{this};
        while (!pending.empty()) {
            auto* node = pending.back();
            pending.pop_back();
            if (visibleOnly && !node->visible_) {
                continue;
            }
            visitor(*node);

            /*
             * Reverse insertion keeps the first child next on this LIFO stack.
             */
            const auto& children = node->children_;
            for (auto i = children.rbegin(); i != children.rend(); ++i) {
                pending.push_back(i->get());
            }
        }
    }

    friend class Scene;

    /**
     * @brief Locate one child without changing the parent's ownership.
     * @param child Node whose address identifies the entry.
     * @return Iterator in the parent's child list, or its end.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Object3D>>::const_iterator ChildEntry(
        const Object3D* child) const noexcept;

    /**
     * @brief Detach the existing child at a validated iterator.
     * @param entry Direct child's entry in children_.
     * @return Owning handle that stays valid after the erase.
     */
    std::shared_ptr<Object3D> DetachChild(
        std::vector<std::shared_ptr<Object3D>>::const_iterator entry) noexcept;

    /**
     * @brief Stable creation identity used as the final painter-order tie breaker.
     */
    std::uint64_t id_;

    /**
     * @brief Let a specialized parent discard child-specific metadata on detach.
     * @param child Detached object, kept alive by the parent for this callback.
     */
    virtual void OnChildRemoved(const Object3D& child) noexcept;

    /**
     * @brief Invalidate the cached authored-body registration in each owning scene.
     */
    void MarkPhysicsChanged() noexcept;

    /**
     * @brief Non-owning reference cleared on detach or parent destruction.
     */
    Object3D* parent_{};

    /**
     * @brief Children in insertion order.
     */
    std::vector<std::shared_ptr<Object3D>> children_;

    /**
     * @brief Local factor inherited by every rendered mesh below this node.
     */
    float opacity_{1.0f};

    /**
     * @brief Allocate settings only for nodes that opt into physics.
     */
    std::unique_ptr<PhysicsBodyProperties> physics_;

    /**
     * @brief Revision of authored physics and membership changes anywhere in this subtree.
     * Zero also identifies untouched visual-only subtrees during hierarchy edits.
     */
    std::uint64_t physics_revision_{};
};

}  // namespace XOS::Nerion
#endif
