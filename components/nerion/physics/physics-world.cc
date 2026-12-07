/**
 * @file physics-world.cc
 * @brief Owns the Bullet world, simulates fixed steps, and synchronizes scene nodes.
 */

#include "physics-world.h"
#include "rigid-body-state.h"
#include "../scene/object-transform.h"

#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/matrix_decompose.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Editable parts of a finite affine scene transform.
 */
struct Pose {
    /**
     * @brief Position in the supplied affine space.
     */
    glm::vec3 translation_;
    /**
     * @brief Unit orientation in the supplied affine space.
     */
    glm::quat rotation_;
    /**
     * @brief Visual scale used independently of Bullet collision dimensions.
     */
    glm::vec3 scale_;
    /**
     * @brief Shear residual, indicating when the visual node requires a matrix.
     */
    glm::vec3 skew_;
};

/**
 * @brief Separate a valid affine matrix into the rotation and translation Bullet can simulate.
 * @param matrix Transform matrix to decompose.
 * @return Rigid translation and rotation extracted from the transform.
 */
Pose Decompose(const glm::mat4& matrix) {
    const auto* values = glm::value_ptr(matrix);
    if (!std::ranges::all_of(
            std::span{values, 16}, [](float value) { return std::isfinite(value); })) {
        throw std::invalid_argument("Physics body transform contains nonfinite values");
    }
    Pose      pose;
    glm::vec4 perspective;
    if (!glm::decompose(
            matrix, pose.scale_, pose.rotation_, pose.translation_, pose.skew_, perspective) ||
        !std::isfinite(glm::length(pose.rotation_)) || glm::length(pose.rotation_) < 1e-5f ||
        !std::isfinite(glm::length(pose.scale_)) ||
        glm::length(perspective - glm::vec4{0, 0, 0, 1}) > 1e-4f) {
        throw std::invalid_argument("Physics body requires an invertible affine scene transform");
    }
    pose.rotation_ = glm::normalize(pose.rotation_);
    return pose;
}

/**
 * @brief Convert only the rigid component of the current scene matrix to a Bullet pose.
 * @param pose Rigid translation and rotation sent to the physics backend.
 * @return Bullet transform built from the renderer pose.
 */
btTransform ToTransform(const Pose& pose) {
    const auto& q = pose.rotation_;
    const auto& t = pose.translation_;
    return btTransform{
        btQuaternion{q.x, q.y, q.z, q.w},
        btVector3{t.x, t.y, t.z}
    };
}

/**
 * @brief Convert simulated rigid motion to local coordinates and retain visual scale and shear.
 * @param state Current state used or updated while executing the operation.
 */
void Publish(Detail::RigidBodyState& state) {
    const auto& transform  = state.native_->getWorldTransform();
    const auto  origin     = Detail::FromBullet(transform.getOrigin());
    const auto  quaternion = transform.getRotation();
    glm::mat4   world      = glm::mat4_cast(
        glm::quat{
            static_cast<float>(quaternion.w()),
            static_cast<float>(quaternion.x()),
            static_cast<float>(quaternion.y()),
            static_cast<float>(quaternion.z())});
    world[3] = {origin.x_, origin.y_, origin.z_, 1};
    world *= glm::mat4{state.visual_stretch_};
    const auto* parent = state.node_->Parent();
    const auto  local  = parent ? glm::inverse(Detail::WorldTransform(*parent)) * world : world;
    const auto  pose   = Decompose(local);
    auto&       node   = *state.node_;
    node.position_.Set(pose.translation_.x, pose.translation_.y, pose.translation_.z);
    node.quaternion_ =
        std::array{pose.rotation_.x, pose.rotation_.y, pose.rotation_.z, pose.rotation_.w};
    node.scale_.Set(pose.scale_.x, pose.scale_.y, pose.scale_.z);
    if (state.matrix_authored_ || glm::length(pose.skew_) > 1e-5f) {
        node.matrix_.emplace();
        std::copy_n(glm::value_ptr(local), node.matrix_->size(), node.matrix_->begin());
    } else {
        node.matrix_.reset();
    }
}

/**
 * @brief Count ancestors for publishing parent transforms before dependent nodes.
 * @param node Scene or imported asset node being processed.
 * @return Number of levels from the position in the scene hierarchy.
 */
unsigned Depth(const Object3D& node) noexcept {
    unsigned depth = 0;
    for (auto* parent = node.Parent(); parent; parent = parent->Parent()) {
        ++depth;
    }
    return depth;
}

/**
 * @brief Allocate a Bullet collision primitive with the exact requested dimensions.
 * @param collider Shape description and dimensions for the new body.
 * @return The owned Bullet collision shape for the collider description.
 */
std::unique_ptr<btCollisionShape> MakeShape(const Collider& collider) {
    const auto size = collider.Dimensions();
    switch (collider.Shape()) {
    case Collider::Kind::BOX:
        return std::make_unique<btBoxShape>(
            btVector3{size.x_ * 0.5f, size.y_ * 0.5f, size.z_ * 0.5f});
    case Collider::Kind::SPHERE:  return std::make_unique<btSphereShape>(size.x_);
    case Collider::Kind::CAPSULE: return std::make_unique<btCapsuleShape>(size.x_, size.y_);
    }
    throw std::invalid_argument("Unknown physics collider");
}

/**
 * @brief Prepare a native body at the scene pose without changing the world.
 * @param node Scene or imported asset node being processed.
 * @param properties Mass, collision and motion properties for the new rigid body.
 * @param sceneManaged Whether the body is owned by the scene integration.
 * @return The owning native rigid body prepared for registration.
 */
std::unique_ptr<Detail::RigidBodyState> PrepareBody(
    const std::shared_ptr<Object3D>& node,
    const PhysicsBodyProperties&     properties,
    bool                             sceneManaged) {
    const auto worldMatrix = Detail::WorldTransform(*node);
    const auto scenePose   = Decompose(worldMatrix);
    auto       state = std::make_unique<Detail::RigidBodyState>(node, properties, sceneManaged);
    state->matrix_authored_ = node->matrix_.has_value();
    state->visual_stretch_ =
        glm::transpose(glm::mat3_cast(scenePose.rotation_)) * glm::mat3{worldMatrix};
    state->shape_        = MakeShape(properties.collider_);
    state->motion_state_ = std::make_unique<btDefaultMotionState>(ToTransform(scenePose));

    const auto& options = properties.options_;
    const bool  dynamic = options.motion_ == RigidBodyOptions::Motion::DYNAMIC;
    const float mass    = dynamic ? options.mass_ : 0.0f;
    btVector3   inertia{0, 0, 0};
    if (dynamic) {
        state->shape_->calculateLocalInertia(mass, inertia);
    }
    btRigidBody::btRigidBodyConstructionInfo info{
        mass, state->motion_state_.get(), state->shape_.get(), inertia};
    info.m_friction       = options.friction_;
    info.m_restitution    = options.restitution_;
    info.m_linearDamping  = options.linear_damping_;
    info.m_angularDamping = options.angular_damping_;
    state->native_        = std::make_unique<btRigidBody>(info);
    if (dynamic && options.ccd_motion_threshold_ > 0) {
        // Bullet sweeps its inner sphere ahead of a fast convex body before committing the step.
        state->native_->setCcdMotionThreshold(options.ccd_motion_threshold_);
        state->native_->setCcdSweptSphereRadius(options.ccd_swept_sphere_radius_);
    }
    if (options.motion_ == RigidBodyOptions::Motion::KINEMATIC) {
        state->native_->setCollisionFlags(
            (state->native_->getCollisionFlags() & ~btCollisionObject::CF_STATIC_OBJECT) |
            btCollisionObject::CF_KINEMATIC_OBJECT);
        state->native_->setActivationState(DISABLE_DEACTIVATION);
    }
    return state;
}

/**
 * @brief Register broadphase membership using the body's authored collision filters.
 * @param world World transform applicable to the object or scene.
 * @param state Current state used or updated while executing the operation.
 * @param handle Backend or scene handle for the selected resource.
 */
void AttachBody(btDiscreteDynamicsWorld& world, Detail::RigidBodyState& state, RigidBody& handle) {
    auto&       native  = *state.native_;
    const auto& options = state.properties_.options_;
    native.setUserPointer(&handle);
    try {
        world.addRigidBody(&native, options.collision_group_, options.collision_mask_);
        state.attached_ = true;
    } catch (...) {
        world.removeRigidBody(&native);
        throw;
    }
}

/**
 * @brief Remove a native body while preserving the detached handle's read-only pose.
 * @param world World transform applicable to the object or scene.
 * @param state Current state used or updated while executing the operation.
 */
void DetachBody(btDiscreteDynamicsWorld& world, Detail::RigidBodyState& state) noexcept {
    world.removeRigidBody(state.native_.get());
    state.attached_ = false;
}

}  // namespace

/**
 * @brief Own Bullet's world components in dependency order.
 */
class PhysicsWorld::Impl final {
public:

    /**
     * @brief Create a collision dispatcher and sequential impulse world.
     * @param settings Platform or device settings for the operation.
     */
    explicit Impl(PhysicsWorldOptions settings)
        : options_(settings),
          dispatcher_(&configuration_),
          world_(&dispatcher_, &broadphase_, &solver_, &configuration_) {
    }

    /**
     * @brief Immutable step interval and per-call work limit.
     */
    PhysicsWorldOptions options_;

    /**
     * @brief Bullet collision algorithm configuration, retained by the dispatcher.
     */
    btDefaultCollisionConfiguration configuration_;

    /**
     * @brief Narrow-phase dispatcher used by the world.
     */
    btCollisionDispatcher dispatcher_;

    /**
     * @brief Bounding-volume tree for overlap candidates and ray queries.
     */
    btDbvtBroadphase broadphase_;

    /**
     * @brief Contact and rigid-body constraint solver.
     */
    btSequentialImpulseConstraintSolver solver_;

    /**
     * @brief Dynamics world borrowing the collision and solver components.
     */
    btDiscreteDynamicsWorld world_;

    /**
     * @brief Strong ownership of registered handles and a unique mapping from scene nodes.
     */
    std::unordered_map<const Object3D*, std::shared_ptr<RigidBody>> bodies_;

    /**
     * @brief Reusable scratch for ordered dynamic-node synchronization.
     */
    std::vector<std::pair<unsigned, Detail::RigidBodyState*>> dynamic_;
};

/**
 * @brief Start an independent world. No graphics device or window is required.
 * @param options Gravity, fixed time step and limits used to initialize the solver.
 */
PhysicsWorld::PhysicsWorld(PhysicsWorldOptions options) {
    if (!std::isfinite(options.fixed_step_) || options.fixed_step_ <= 1e-6f ||
        options.fixed_step_ > 1 || options.max_substeps_ == 0 || options.max_substeps_ > 256) {
        throw std::invalid_argument("Invalid physics fixed step or substep count");
    }
    const auto gravity = Detail::ToBullet(options.gravity_);
    impl_              = std::make_unique<Impl>(options);
    impl_->world_.setGravity(gravity);
}

/**
 * @brief Detach all registered bodies and release the solver.
 */
PhysicsWorld::~PhysicsWorld() {
    for (const auto& [node, body] : impl_->bodies_) {
        DetachBody(impl_->world_, *body->state_);
    }
}

/**
 * @brief Attach a node to the solver at its current world pose.
 * @param node Scene node associated with the physics body.
 * @param collider Collision shape used when the node is registered.
 * @param options Motion and material properties used to create the body.
 * @return Shared handle to the newly attached body.
 */
std::shared_ptr<RigidBody> PhysicsWorld::AddBody(
    const std::shared_ptr<Object3D>& node,
    const Collider&                  collider,
    const RigidBodyOptions&          options) {
    if (!node || impl_->bodies_.contains(node.get())) {
        throw std::invalid_argument("Invalid or already registered physics body");
    }
    options.Validate();
    return RegisterBody(PrepareBody(node, {collider, options}, false));
}

/**
 * @brief Publish a prepared body and roll back its lookup if native attachment fails.
 * @param state Prepared state and native objects for the body.
 * @return Shared handle retaining the published body.
 */
std::shared_ptr<RigidBody> PhysicsWorld::RegisterBody(
    std::unique_ptr<Detail::RigidBodyState> state) {
    auto       result       = std::shared_ptr<RigidBody>(new RigidBody(std::move(state)));
    const auto registration = impl_->bodies_.emplace(result->Node().get(), result).first;
    try {
        AttachBody(impl_->world_, *result->state_, *result);
    } catch (...) {
        impl_->bodies_.erase(registration);
        throw;
    }
    return result;
}

/**
 * @brief Synchronize authored bodies below a borrowed scene root.
 * @param root Root of the scene or view tree to traverse.
 * @details Call after editing the tree or Object3D::SetPhysics. Reuses unchanged bodies and
 * removes authored bodies outside the supplied subtree. Manually added bodies remain
 * registered.
 */
void PhysicsWorld::SyncScene(const Object3D& root) {
    SyncNodes(root.Children());
}

/**
 * @brief Synchronize an owned subtree including its root. Pass null to clear authored bodies.
 * @param root Root of the scene or view tree to traverse.
 */
void PhysicsWorld::SyncScene(const std::shared_ptr<Object3D>& root) {
    SyncNodes(root ? std::span{&root, 1} : std::span<const std::shared_ptr<Object3D>>{});
}

/**
 * @brief Find the current body for a node, or return an empty handle if it is unregistered.
 * @param node Scene node associated with the physics body.
 * @return Shared handle to the attached body, or an empty handle if the node is unregistered.
 */
std::shared_ptr<RigidBody> PhysicsWorld::GetBody(const Object3D& node) const {
    const auto registration = impl_->bodies_.find(&node);
    return registration != impl_->bodies_.end() ? registration->second : nullptr;
}

/**
 * @brief Reconcile one authored forest after preparing all changed bodies.
 * @param roots Scene roots whose authored bodies must be reconciled.
 */
void PhysicsWorld::SyncNodes(std::span<const std::shared_ptr<Object3D>> roots) {
    // Finish transform validation before altering any live native body.
    std::unordered_set<const Object3D*>                  authored;
    std::vector<std::unique_ptr<Detail::RigidBodyState>> prepared;
    const auto collect = [&](const auto& self, const std::shared_ptr<Object3D>& node) -> void {
        // A manually registered body takes precedence over authored properties on the same node.
        if (const auto* properties = node->GetPhysics()) {
            const auto existing = impl_->bodies_.find(node.get());
            if (existing == impl_->bodies_.end() || existing->second->state_->scene_managed_) {
                authored.insert(node.get());
                if (existing == impl_->bodies_.end() ||
                    existing->second->state_->properties_ != *properties) {
                    prepared.push_back(PrepareBody(node, *properties, true));
                }
            }
        }
        for (const auto& child : node->Children()) {
            self(self, child);
        }
    };
    for (const auto& root : roots) {
        collect(collect, root);
    }

    for (auto& state : prepared) {
        const auto existing = impl_->bodies_.find(state->node_.get());
        if (existing == impl_->bodies_.end()) {
            static_cast<void>(RegisterBody(std::move(state)));
            continue;
        }
        // Keep the public handle and preserve dynamic velocity across compatible edits.
        auto& handle   = *existing->second;
        auto& previous = *handle.state_;
        if (state->properties_.options_.motion_ == RigidBodyOptions::Motion::DYNAMIC &&
            previous.properties_.options_.motion_ == RigidBodyOptions::Motion::DYNAMIC) {
            state->native_->setLinearVelocity(previous.native_->getLinearVelocity());
            state->native_->setAngularVelocity(previous.native_->getAngularVelocity());
        }
        // The old registration remains valid if Bullet cannot attach the new shape or filter.
        AttachBody(impl_->world_, *state, handle);
        DetachBody(impl_->world_, previous);
        // Preserve references returned by RigidBody::Node as well as the handle itself.
        std::swap(previous, *state);
    }
    // Reconcile only scene-managed bodies. Manual registrations remain queryable outside this
    // subtree.
    std::erase_if(impl_->bodies_, [&](const auto& entry) {
        auto& state = *entry.second->state_;
        if (!state.scene_managed_ || authored.contains(entry.first)) {
            return false;
        }
        DetachBody(impl_->world_, state);
        return true;
    });
}

/**
 * @brief Remove a body from this world; any outstanding shared handle remains valid.
 * @param body Body handle whose native registration or pose is updated.
 * @return True when the requested body belonged to this world and was removed.
 */
bool PhysicsWorld::RemoveBody(const RigidBody& body) noexcept {
    const auto registered = impl_->bodies_.find(body.Node().get());
    if (registered == impl_->bodies_.end() || registered->second.get() != &body) {
        return false;
    }
    DetachBody(impl_->world_, *body.state_);
    impl_->bodies_.erase(registered);
    return true;
}

/**
 * @brief Advance bounded fixed steps and publish dynamic transforms to their scene nodes.
 * @param seconds Elapsed time in seconds.
 * @return Number of solver steps executed in this tick.
 */
unsigned PhysicsWorld::Step(float seconds) {
    if (!std::isfinite(seconds) || seconds < 0) {
        throw std::invalid_argument("Physics frame time must be finite and nonnegative");
    }
    // Paused and empty ticks perform no solver or scene work, preserving body
    // velocities for the next step.
    if (seconds == 0 || !IsEnabled()) {
        return 0;
    }
    // Collect dynamic outputs separately while publishing edited kinematic inputs before the solver
    // reads them.
    auto& dynamic = impl_->dynamic_;
    dynamic.clear();
    for (const auto& [node, body] : impl_->bodies_) {
        auto& state = *body->state_;
        if (state.properties_.options_.motion_ == RigidBodyOptions::Motion::KINEMATIC) {
            state.motion_state_->setWorldTransform(
                ToTransform(Decompose(Detail::WorldTransform(*node))));
        } else if (state.properties_.options_.motion_ == RigidBodyOptions::Motion::DYNAMIC) {
            dynamic.emplace_back(Depth(*node), &state);
        }
    }
    const auto fixed = impl_->options_.fixed_step_;
    const auto limit = impl_->options_.max_substeps_;
    // Cap catch-up work after a stalled host frame so a long pause cannot saturate subsequent
    // ticks.
    const auto steps = impl_->world_.stepSimulation(
        std::min(seconds, fixed * limit), static_cast<int>(limit), fixed);
    if (steps > 0) {
        // Publish ancestors first because a child's local pose is derived from the current parent
        // world transform.
        std::ranges::sort(dynamic, {}, &std::pair<unsigned, Detail::RigidBodyState*>::first);
        for (const auto& [depth, state] : dynamic) {
            Publish(*state);
        }
    }
    return std::min(static_cast<unsigned>(steps), limit);
}

/**
 * @brief Pause or resume stepping while preserving bodies and their velocities.
 * @param enabled Whether the solver should advance on subsequent Step calls.
 */
void PhysicsWorld::SetEnabled(bool enabled) noexcept {
    impl_->options_.enabled_ = enabled;
}

/**
 * @brief Return whether Step advances this world.
 * @return True when simulation steps are enabled.
 */
bool PhysicsWorld::IsEnabled() const noexcept {
    return impl_->options_.enabled_;
}

/**
 * @brief Reposition an attached body to its edited scene pose and optionally clear velocity.
 * @param body Body handle whose native registration or pose is updated.
 * @param resetVelocity Whether to clear linear and angular velocity after repositioning.
 */
void PhysicsWorld::SyncFromScene(RigidBody& body, bool resetVelocity) {
    const auto registered = impl_->bodies_.find(body.Node().get());
    if (registered == impl_->bodies_.end() || registered->second.get() != &body) {
        throw std::invalid_argument("A body can only be synchronized by its owning world");
    }
    auto&      state       = *body.state_;
    const auto worldMatrix = Detail::WorldTransform(*state.node_);
    const auto pose        = Decompose(worldMatrix);
    state.visual_stretch_ = glm::transpose(glm::mat3_cast(pose.rotation_)) * glm::mat3{worldMatrix};
    const auto transform  = ToTransform(pose);
    state.native_->setCenterOfMassTransform(transform);
    state.native_->setInterpolationWorldTransform(transform);
    state.motion_state_->setWorldTransform(transform);
    if (resetVelocity) {
        const btVector3 zero{0, 0, 0};
        state.native_->clearForces();
        state.native_->setLinearVelocity(zero);
        state.native_->setAngularVelocity(zero);
        state.native_->setInterpolationLinearVelocity(zero);
        state.native_->setInterpolationAngularVelocity(zero);
    }
    state.native_->activate(true);
    impl_->world_.updateSingleAabb(state.native_.get());
}

/**
 * @brief Intersect a world-space segment and return its closest matching collider.
 * @param from Segment start in world coordinates.
 * @param to Segment end in world coordinates.
 * @param mask Collision group mask used to filter ray hits.
 * @return Closest matching hit, or an empty result when the segment misses.
 */
std::optional<RayHit> PhysicsWorld::Raycast(Vec3 from, Vec3 to, std::uint16_t mask) const {
    const auto start = Detail::ToBullet(from);
    const auto end   = Detail::ToBullet(to);
    if ((end - start).length2() == 0) {
        return std::nullopt;
    }
    btCollisionWorld::ClosestRayResultCallback hit{start, end};
    // A query matches any body's declared group selected by mask.
    hit.m_collisionFilterGroup = 0xffff;
    hit.m_collisionFilterMask  = mask;
    impl_->world_.rayTest(start, end, hit);
    if (!hit.hasHit()) {
        return std::nullopt;
    }
    const auto* body = static_cast<const RigidBody*>(hit.m_collisionObject->getUserPointer());
    return RayHit{
        impl_->bodies_.at(body->Node().get()),
        Detail::FromBullet(hit.m_hitPointWorld),
        Detail::FromBullet(hit.m_hitNormalWorld),
        static_cast<float>(hit.m_closestHitFraction)};
}

}  // namespace XOS::Nerion
