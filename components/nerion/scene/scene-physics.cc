/**
 * @file scene-physics.cc
 * @brief Connect the authored scene tree to its optional Jolt world.
 */

#include "scene.h"

#if defined(NXR_HAS_JOLT)
#include "../physics/physics-world.h"
#endif

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Start a fresh, scene-owned physics world and register the authored descendants.
 * @param options Initial gravity, fixed step, substep limit and enabled state.
 * @return World owned by this Scene until replaced or disabled.
 * @throws std::logic_error If Jolt is unavailable in the build.
 */
PhysicsWorld& Scene::EnablePhysics(const PhysicsWorldOptions& options) {
#if defined(NXR_HAS_JOLT)
    // Prepare all authored descendants before retiring an existing simulation.
    auto world = std::make_shared<PhysicsWorld>(options);
    world->SyncScene(*this);
    physics_world_                 = std::move(world);
    physics_synchronized_revision_ = physics_revision_;
    return *physics_world_;
#else
    static_cast<void>(options);
    throw std::logic_error("Scene physics requires a Jolt-enabled NXR build");
#endif
}

/**
 * @brief Detach scene bodies and release their world. Use PhysicsWorld::SetEnabled to pause.
 */
void Scene::DisablePhysics() noexcept {
    physics_world_.reset();
}

/**
 * @brief Pause or resume an existing world without replacing its bodies.
 * @param enabled Start a default world on the first request to simulate.
 */
void Scene::SetPhysicsEnabled(bool enabled) {
#if defined(NXR_HAS_JOLT)
    if (physics_world_) {
        physics_world_->SetEnabled(enabled);
        return;
    }
#endif
    if (enabled) {
        EnablePhysics();
    }
}

/**
 * @brief Read the current world switch without triggering scene synchronization.
 * @return True while the scene can advance its physics simulation.
 */
bool Scene::IsPhysicsEnabled() const noexcept {
#if defined(NXR_HAS_JOLT)
    return physics_world_ && physics_world_->IsEnabled();
#else
    return false;
#endif
}

/**
 * @brief Borrow the configured world after reconciling pending edits, or return nullptr.
 * @return Borrowed physics world, or null when physics is disabled for the scene.
 */
PhysicsWorld* Scene::GetPhysicsWorld() {
#if defined(NXR_HAS_JOLT)
    // Revisit the tree only after physics settings or ownership have changed.
    if (physics_world_ && physics_revision_ != physics_synchronized_revision_) {
        physics_world_->SyncScene(*this);
        physics_synchronized_revision_ = physics_revision_;
    }
#endif
    return physics_world_.get();
}

/**
 * @brief Apply pending physics edits and advance the Scene once on the host update thread.
 * @param seconds Elapsed time since the preceding simulation tick.
 * @return Number of fixed solver steps. Zero when the Scene has no active solver.
 */
unsigned Scene::StepPhysics(float seconds) {
#if defined(NXR_HAS_JOLT)
    if (auto* world = GetPhysicsWorld()) {
        return world->Step(seconds);
    }
#else
    static_cast<void>(seconds);
#endif
    return 0;
}

}  // namespace XOS::Nerion
