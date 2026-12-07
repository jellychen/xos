/**
 * @file physics-world.h
 * @brief Optional Bullet world controlled by the host application.
 */

#ifndef NXR_PHYSICS_PHYSICS_WORLD_H
#define NXR_PHYSICS_PHYSICS_WORLD_H

#include "collider.h"
#include "ray-hit.h"
#include "rigid-body.h"
#include "rigid-body-options.h"
#include "world-options.h"

#include <optional>
#include <span>

namespace XOS::Nerion {

/**
 * @brief Simulate on the scene's editing thread and submit rendering after Step().
 */
class PhysicsWorld final {
public:

    /**
     * @brief Start an independent world. No graphics device or window is required.
     */
    explicit PhysicsWorld(PhysicsWorldOptions options = {});

    /**
     * @brief Detach all registered bodies and release the solver.
     */
    ~PhysicsWorld();

    /**
     * @brief Disallows duplicating ownership of the Bullet world and its registered bodies.
     */
    PhysicsWorld(const PhysicsWorld&) = delete;

    /**
     * @brief Disallows replacing the Bullet world and its registered bodies by copy.
     */
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    /**
     * @brief Attach a node to the solver at its current world pose.
     */
    [[nodiscard]] std::shared_ptr<RigidBody> AddBody(
        const std::shared_ptr<Object3D>& node,
        const Collider&                  collider,
        const RigidBodyOptions&          options = {});

    /**
     * @brief Synchronize authored bodies below a borrowed scene root.
     * @details Call after editing the tree or Object3D::SetPhysics. Reuses unchanged bodies and
     * removes authored bodies outside the supplied subtree. Manually added bodies remain
     * registered.
     */
    void SyncScene(const Object3D& root);

    /**
     * @brief Synchronize an owned subtree including its root. Pass null to clear authored bodies.
     */
    void SyncScene(const std::shared_ptr<Object3D>& root);

    /**
     * @brief Find the current body for a node, or return an empty handle if it is unregistered.
     */
    [[nodiscard]] std::shared_ptr<RigidBody> GetBody(const Object3D& node) const;

    /**
     * @brief Remove a body from this world; any outstanding shared handle remains valid.
     */
    bool RemoveBody(const RigidBody& body) noexcept;

    /**
     * @brief Advance bounded fixed steps and publish dynamic transforms to their scene nodes.
     * @return Number of solver steps executed in this tick.
     */
    unsigned Step(float seconds);

    /**
     * @brief Pause or resume stepping while preserving bodies and their velocities.
     */
    void SetEnabled(bool enabled) noexcept;

    /**
     * @brief Return whether Step advances this world.
     */
    [[nodiscard]] bool IsEnabled() const noexcept;

    /**
     * @brief Reposition an attached body to its edited scene pose and optionally clear velocity.
     */
    void SyncFromScene(RigidBody& body, bool resetVelocity = true);

    /**
     * @brief Intersect a world-space segment and return its closest matching collider.
     */
    [[nodiscard]] std::optional<RayHit> Raycast(Vec3 from, Vec3 to, std::uint16_t mask = 0xffff)
        const;

private:

    class Impl;

    /**
     * @brief Reconcile one authored forest after preparing all changed bodies.
     */
    void SyncNodes(std::span<const std::shared_ptr<Object3D>> roots);

    /**
     * @brief Publish a prepared body and roll back its lookup if native attachment fails.
     */
    [[nodiscard]] std::shared_ptr<RigidBody> RegisterBody(
        std::unique_ptr<Detail::RigidBodyState> state);

    /**
     * @brief Solver, broadphase, collision data and the world's owning body references.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Nerion
#endif
