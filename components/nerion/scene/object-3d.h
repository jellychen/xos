/**
 * @file object-3d.h
 * @brief Node whose parent owns its children. Edit the scene on the submission thread between
 * frames.
 */

#ifndef NXR_SCENE_OBJECT_3D_H
#define NXR_SCENE_OBJECT_3D_H

#include "../core/vec3.h"
#include "../physics/physics-body-properties.h"
#include "layers.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

    friend class Scene;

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
