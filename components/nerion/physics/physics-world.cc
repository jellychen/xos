/**
 * @file physics-world.cc
 * @brief Owns the Jolt world, simulates fixed steps, and synchronizes scene nodes.
 */

#include "physics-world.h"
#include "rigid-body-state.h"
#include "../scene/object-transform.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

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
     * @brief Visual scale used independently of Jolt collision dimensions.
     */
    glm::vec3 scale_;
    /**
     * @brief Shear residual, indicating when the visual node requires a matrix.
     */
    glm::vec3 skew_;
};

/**
 * @brief Separate a valid affine matrix into the rotation and translation Jolt can simulate.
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
 * @brief Register shared types once, without replacing a host-owned Jolt runtime.
 */
class JoltRuntime final {
public:

    /**
     * @brief Initialize Jolt before constructing any native solver or shape.
     * @throws std::logic_error If the headers and linked library disagree.
     */
    JoltRuntime() {
        if (!JPH::VerifyJoltVersionID()) {
            throw std::logic_error("Jolt library and headers have incompatible build options");
        }
        if (!JPH::Factory::sInstance) {
            JPH::RegisterDefaultAllocator();
            factory_                = std::make_unique<JPH::Factory>();
            JPH::Factory::sInstance = factory_.get();
            JPH::RegisterTypes();
        }
    }

    /**
     * @brief Release only the type registrations installed by Nerion.
     */
    ~JoltRuntime() {
        if (factory_ && JPH::Factory::sInstance == factory_.get()) {
            JPH::UnregisterTypes();
            JPH::Factory::sInstance = nullptr;
        }
    }

private:

    /**
     * @brief Owned only when no host-managed factory was present.
     */
    std::unique_ptr<JPH::Factory> factory_;
};

/**
 * @brief Keep all 16 bits of both group and mask independently of Jolt object layer width.
 */
class GroupFilter final : public JPH::GroupFilter {
public:

    /**
     * @brief Require mutual permission for a contact.
     * @param a First body's group and mask.
     * @param b Second body's group and mask.
     * @return True when each mask accepts at least one group of its counterpart.
     */
    bool CanCollide(const JPH::CollisionGroup& a, const JPH::CollisionGroup& b) const override {
        return (a.GetGroupID() & b.GetSubGroupID()) && (b.GetGroupID() & a.GetSubGroupID());
    }
};

/**
 * @brief Reject unwanted groups before selecting the nearest hit.
 */
class RayFilter final : public JPH::BodyFilter {
public:

    /**
     * @brief Select ray-visible groups.
     * @param mask Group bits accepted by this query.
     */
    explicit RayFilter(std::uint16_t mask) : mask_(mask) {
    }

    /**
     * @brief Filter a candidate while Jolt holds its read lock.
     * @param body Candidate in the broad phase.
     * @return True if the ray accepts the candidate's group.
     */
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        return (body.GetCollisionGroup().GetGroupID() & mask_) != 0;
    }

private:

    /**
     * @brief Bit mask supplied by the caller.
     */
    std::uint16_t mask_;
};

/**
 * @brief Convert simulated rigid motion to local coordinates and retain visual scale and shear.
 * @param state Attached dynamic body whose node is updated.
 */
void Publish(Detail::RigidBodyState& state) {
    JPH::RVec3 position;
    JPH::Quat  rotation;
    state.bodies_->GetPositionAndRotation(state.id_, position, rotation);
    const auto origin = Detail::FromJolt(position);
    auto       world  = glm::mat4_cast(
        glm::quat{rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ()});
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
 * @brief Convert a primitive or fit the node's own geometry in its rigid coordinate frame.
 * @param state Validated visual stretch and authored collision description.
 * @return Shape whose local origin coincides with the scene node pivot.
 */
JPH::ShapeRefC MakeShape(const Detail::RigidBodyState& state) {
    const auto& collider = state.properties_.collider_;
    const auto  size     = collider.Dimensions();
    switch (collider.Shape()) {
    case Collider::Kind::BOX:      return new JPH::BoxShape(Detail::ToJolt(size) * 0.5f);
    case Collider::Kind::SPHERE:   return new JPH::SphereShape(size.x_);
    case Collider::Kind::CAPSULE:  return new JPH::CapsuleShape(size.y_ * 0.5f, size.x_);
    case Collider::Kind::AUTO_BOX: {
        const auto bounds = Detail::ObjectBounds(*state.node_, glm::mat4{state.visual_stretch_});
        if (!bounds) {
            return new JPH::BoxShape(JPH::Vec3::sReplicate(0.5f));
        }
        const auto lo     = Detail::ToJolt(bounds->minimum_);
        const auto hi     = Detail::ToJolt(bounds->maximum_);
        const auto center = (hi + lo) * 0.5f;
        /*
         * A plane or line still needs a positive contact thickness. Keep a displaced
         * geometry center separate from the pivot used by the transform gizmo.
         */
        const auto     half = JPH::Vec3::sMax((hi - lo) * 0.5f, JPH::Vec3::sReplicate(0.001f));
        JPH::ShapeRefC box  = new JPH::BoxShape(half);
        if (!center.IsNearZero()) {
            return new JPH::RotatedTranslatedShape(center, JPH::Quat::sIdentity(), box);
        }
        return box;
    }
    }
    throw std::invalid_argument("Unknown physics collider");
}

/**
 * @brief Prepare shape and pose before changing any live registration.
 * @param node Owner of the authored world transform.
 * @param properties Validated shape and motion options.
 * @param sceneManaged Whether SyncScene controls membership.
 * @return Pending native settings owned by the new handle state.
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

    const auto& options = properties.options_;
    const auto& t       = scenePose.translation_;
    const auto& q       = scenePose.rotation_;
    const auto type = options.motion_ == RigidBodyOptions::Motion::STATIC ? JPH::EMotionType::Static
                      : options.motion_ == RigidBodyOptions::Motion::KINEMATIC
                          ? JPH::EMotionType::Kinematic
                          : JPH::EMotionType::Dynamic;
    state->pending_ = std::make_unique<JPH::BodyCreationSettings>(
        MakeShape(*state), JPH::RVec3{t.x, t.y, t.z}, JPH::Quat{q.x, q.y, q.z, q.w}, type, 0);
    auto& info              = *state->pending_;
    info.mUserData          = reinterpret_cast<std::uintptr_t>(node.get());
    info.mFriction          = options.friction_;
    info.mRestitution       = options.restitution_;
    info.mMaxLinearVelocity = 1.0e6f;
    if (type == JPH::EMotionType::Dynamic) {
        info.mOverrideMassProperties       = JPH::EOverrideMassProperties::CalculateInertia;
        info.mMassPropertiesOverride.mMass = options.mass_;
    }
    return state;
}

/**
 * @brief Snapshot readable properties before giving Jolt its body slot back.
 * @param state Attached handle whose registration ends here.
 */
void DetachBody(Detail::RigidBodyState& state) noexcept {
    auto& bodies    = *state.bodies_;
    state.position_ = Detail::FromJolt(bodies.GetPosition(state.id_));
    state.velocity_ = Detail::FromJolt(bodies.GetLinearVelocity(state.id_));
    bodies.RemoveBody(state.id_);
    bodies.DestroyBody(state.id_);
    state.bodies_ = nullptr;
    state.id_     = JPH::BodyID{};
}

}  // namespace

/**
 * @brief Own the world and its borrowed dependencies in destruction-safe order.
 */
class PhysicsWorld::Impl final {
public:

    /**
     * @brief Prepare an independent solver for the host's editing thread.
     * @param settings Validated timing and gravity.
     */
    explicit Impl(PhysicsWorldOptions settings) : options_(settings) {
        world_.Init(65536, 0, 65536, 16384, layers_, broad_filter_, pairs_);
        auto physics             = world_.GetPhysicsSettings();
        physics.mPenetrationSlop = 0.002f;
        physics.mMinVelocityForRestitution = settings.min_bounce_speed_;
        physics.mPointVelocitySleepThreshold = settings.sleep_speed_;
        world_.SetPhysicsSettings(physics);
    }

    /**
     * @brief Publish prepared settings and remember the world-owned ID.
     * @param state New or replacement body with a validated pose.
     * @throws std::runtime_error When no body slot is available.
     */
    void Attach(Detail::RigidBodyState& state) {
        const auto& options = state.properties_.options_;
        auto&       info    = *state.pending_;
        info.mCollisionGroup =
            JPH::CollisionGroup(filter_, options.collision_group_, options.collision_mask_);
        /*
         * Nerion exposes loss per second. Jolt multiplies by (1 - damping * dt)
         * on each solver tick, so convert the authored fraction once at registration.
         */
        const auto damping = [step = options_.fixed_step_](float loss) {
            return loss == 1 ? 1.0f / step : -std::expm1(step * std::log1p(-loss)) / step;
        };
        info.mLinearDamping   = damping(options.linear_damping_);
        info.mAngularDamping  = damping(options.angular_damping_);
        auto&      bodies     = world_.GetBodyInterface();
        const auto activation = info.mMotionType == JPH::EMotionType::Static
                                    ? JPH::EActivation::DontActivate
                                    : JPH::EActivation::Activate;
        state.id_             = bodies.CreateAndAddBody(info, activation);
        if (state.id_.IsInvalid()) {
            throw std::runtime_error("Jolt rigid body capacity exceeded");
        }
        state.bodies_ = &bodies;
        state.pending_.reset();
    }

    /**
     * @brief Fixed solver timing and fractional time carried into the next host update.
     */
    PhysicsWorldOptions options_;
    double              remainder_{};

    /**
     * @brief One broad-phase layer, with full group filtering on each body pair.
     */
    JPH::BroadPhaseLayerInterfaceTable layers_{1, 1};
    JPH::ObjectVsBroadPhaseLayerFilter broad_filter_;
    JPH::ObjectLayerPairFilter         pairs_;
    JPH::Ref<JPH::GroupFilter>         filter_{new GroupFilter};

    /**
     * @brief Reusable scratch with heap fallback and a synchronous host-thread scheduler.
     */
    JPH::TempAllocatorImplWithMallocFallback scratch_{4 * 1024 * 1024};
    JPH::JobSystemSingleThreaded             jobs_{JPH::cMaxPhysicsJobs};
    JPH::PhysicsSystem                       world_;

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
    if (!std::isfinite(options.min_bounce_speed_) || options.min_bounce_speed_ < 0) {
        throw std::invalid_argument("Invalid minimum bounce speed");
    }
    if (!std::isfinite(options.sleep_speed_) || options.sleep_speed_ <= 0) {
        throw std::invalid_argument("Invalid physics sleep speed");
    }
    static JoltRuntime runtime;
    const auto         gravity = Detail::ToJolt(options.gravity_);
    impl_                      = std::make_unique<Impl>(options);
    impl_->world_.SetGravity(gravity);
}

/**
 * @brief Detach all registered bodies and release the solver.
 */
PhysicsWorld::~PhysicsWorld() {
    for (const auto& [node, body] : impl_->bodies_) {
        DetachBody(*body->state_);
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
        impl_->Attach(*result->state_);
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
        if (const auto* properties = node->GetPhysics(); properties && properties->enabled_) {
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
            previous.bodies_->GetLinearAndAngularVelocity(
                previous.id_, state->pending_->mLinearVelocity, state->pending_->mAngularVelocity);
        }
        // The old registration remains valid if Jolt cannot attach the new shape or filter.
        impl_->Attach(*state);
        DetachBody(previous);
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
        DetachBody(state);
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
    DetachBody(*body.state_);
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
    const double   fixed   = impl_->options_.fixed_step_;
    const unsigned limit   = impl_->options_.max_substeps_;
    const double   elapsed = impl_->remainder_ + std::min<double>(seconds, fixed * limit);
    const auto     steps   = std::min(static_cast<unsigned>(elapsed / fixed), limit);
    if (steps == 0) {
        impl_->remainder_ = elapsed;
        return 0;
    }

    auto& dynamic = impl_->dynamic_;
    dynamic.clear();
    for (const auto& [node, body] : impl_->bodies_) {
        auto&      state  = *body->state_;
        const auto motion = state.properties_.options_.motion_;
        if (motion == RigidBodyOptions::Motion::KINEMATIC) {
            const auto  pose = Decompose(Detail::WorldTransform(*node));
            const auto& t    = pose.translation_;
            const auto& q    = pose.rotation_;
            state.bodies_->MoveKinematic(
                state.id_,
                {t.x, t.y, t.z},
                {q.x, q.y, q.z, q.w},
                static_cast<float>(steps * fixed));
        } else if (motion == RigidBodyOptions::Motion::DYNAMIC) {
            dynamic.emplace_back(Depth(*node), &state);
        }
    }

    impl_->remainder_ = elapsed - steps * fixed;
    for (unsigned step = 0; step < steps; ++step) {
        for (const auto& entry : dynamic) {
            auto&       state     = *entry.second;
            const float threshold = state.properties_.options_.ccd_motion_threshold_;
            if (threshold > 0) {
                const auto speed = state.bodies_->GetLinearVelocity(state.id_).Length();
                state.bodies_->SetMotionQuality(
                    state.id_,
                    speed * fixed >= threshold ? JPH::EMotionQuality::LinearCast
                                               : JPH::EMotionQuality::Discrete);
            }
        }
        if (impl_->world_.Update(impl_->options_.fixed_step_, 1, &impl_->scratch_, &impl_->jobs_) !=
            JPH::EPhysicsUpdateError::None) {
            throw std::runtime_error("Jolt contact or body pair capacity exceeded");
        }
    }
    {
        // Publish ancestors first because a child's local pose is derived from the current parent
        // world transform.
        std::ranges::sort(dynamic, {}, &std::pair<unsigned, Detail::RigidBodyState*>::first);
        for (const auto& [depth, state] : dynamic) {
            Publish(*state);
        }
    }
    return steps;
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
    const auto& t         = pose.translation_;
    const auto& q         = pose.rotation_;
    const bool  fixed     = state.properties_.options_.motion_ == RigidBodyOptions::Motion::STATIC;
    state.bodies_->SetPositionAndRotation(
        state.id_,
        {t.x, t.y, t.z},
        {q.x, q.y, q.z, q.w},
        fixed ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (resetVelocity && !fixed) {
        state.bodies_->SetLinearAndAngularVelocity(
            state.id_, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    }
}

/**
 * @brief Intersect a world-space segment and return its closest matching collider.
 * @param from Segment start in world coordinates.
 * @param to Segment end in world coordinates.
 * @param mask Collision group mask used to filter ray hits.
 * @return Closest matching hit, or an empty result when the segment misses.
 */
std::optional<RayHit> PhysicsWorld::Raycast(Vec3 from, Vec3 to, std::uint16_t mask) const {
    const auto start = Detail::ToJolt(from);
    const auto end   = Detail::ToJolt(to);
    if ((end - start).LengthSq() == 0 || !mask) {
        return std::nullopt;
    }
    const JPH::RRayCast ray{start, end - start};
    JPH::RayCastResult  hit;
    if (!impl_->world_.GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, RayFilter{mask})) {
        return std::nullopt;
    }
    const auto& bodies = impl_->world_.GetBodyInterface();
    const auto* node   = reinterpret_cast<const Object3D*>(bodies.GetUserData(hit.mBodyID));
    const auto  point  = ray.GetPointOnRay(hit.mFraction);
    const auto  normal =
        bodies.GetTransformedShape(hit.mBodyID).GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point);
    return RayHit{
        impl_->bodies_.at(node), Detail::FromJolt(point), Detail::FromJolt(normal), hit.mFraction};
}

}  // namespace XOS::Nerion
