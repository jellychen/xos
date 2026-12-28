#include "playback.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/object-transform.h"
#ifdef NXR_HAS_JOLT
#include "components/nerion/physics/physics-world.h"
#endif
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {
using Node3D = Nerion::Object3D;

void Apply(Node3D& node, const MotionPose& p) {
    node.position_.Set(p[0], p[1], p[2]);
    node.rotation_.Set(p[3], p[4], p[5]);
    node.scale_.Set(p[6], p[7], p[8]);
}

#ifdef NXR_HAS_JOLT
// Keep the solver in meters and account for mesh origins away from their box centers.
void SetProxy(Node3D& node, const MotionPose& p, glm::vec3 center) {
    node.rotation_.Set(p[3], p[4], p[5]);
    auto offset =
        glm::mat3(Nerion::Detail::LocalRotation(node)) * (center * glm::vec3{p[6], p[7], p[8]});
    node.position_.Set(
        (p[0] + offset.x) * .001f, (p[1] + offset.y) * .001f, (p[2] + offset.z) * .001f);
}

MotionPose FromProxy(const Node3D& node, MotionPose pose, glm::vec3 center) {
    auto rotation = Nerion::Detail::LocalRotation(node);
    glm::extractEulerAngleXYZ(rotation, pose[3], pose[4], pose[5]);
    auto offset = glm::mat3(rotation) * (center * glm::vec3{pose[6], pose[7], pose[8]});
    pose[0]     = node.position_.x_ * 1000 - offset.x;
    pose[1]     = node.position_.y_ * 1000 - offset.y;
    pose[2]     = node.position_.z_ * 1000 - offset.z;
    return pose;
}
#endif
}

// Physics publishes rotations modulo a full turn. Blend orientations along the
// shortest arc, even if the equivalent XYZ angles wrapped between two samples.
MotionPose Motion::BlendRigid(const MotionPose& a, const MotionPose& b, float weight) {
    auto pose = a;
    for (int axis = 0; axis < 3; ++axis) {
        pose[axis + 6] = std::lerp(a[axis + 6], b[axis + 6], weight);
        pose[axis]     = std::lerp(a[axis], b[axis], weight);
    }
    if (a[3] != b[3] || a[4] != b[4] || a[5] != b[5]) {
        const auto orientation = [](const MotionPose& p) {
            return glm::quat_cast(glm::eulerAngleXYZ(p[3], p[4], p[5]));
        };
        const auto q = glm::slerp(orientation(a), orientation(b), weight);
        glm::extractEulerAngleXYZ(glm::mat4_cast(q), pose[3], pose[4], pose[5]);
    }
    return pose;
}

MotionPose Playback::Read(const Node3D& node) {
    const auto& p = node.position_;
    const auto& r = node.rotation_;
    const auto& s = node.scale_;
    return {p.x_, p.y_, p.z_, r.x_, r.y_, r.z_, s.x_, s.y_, s.z_};
}

MotionPose Playback::Authored(int index, const Node3D& root) const {
    // Unwrap an isolated test drop first, then the paused timeline underneath it.
    auto pose = Read(root);
    for (auto layer = this; layer; layer = layer->paused_.get()) {
        const auto it = layer->tracks_.find(index);
        if (it != layer->tracks_.end() && it->second.root_.get() == &root &&
            it->second.displayed_ == pose) {
            pose = it->second.original_;
        }
    }
    return pose;
}

Playback::~Playback() {
    for (const auto& [i, t] : tracks_) {
        if (Read(*t.root_) == t.displayed_) {
            Apply(*t.root_, t.original_);
        }
    }
}

void Playback::Add(
    int                              index,
    const std::shared_ptr<Node3D>&   root,
    const Motion&                    m,
    bool                             sphere,
    glm::vec3                        center,
    glm::vec3                        size,
    const std::optional<MotionPose>& launch) {
    const auto base = Read(*root);
    auto&      t = tracks_.emplace(index, Track{root, m, base, base, center, {}, {}}).first->second;
#ifdef NXR_HAS_JOLT
    if (!m.enabled_ || !simulation_.enabled_) {
        return;
    }
    if (!simulation_.Valid() || !m.Valid()) {
        throw std::invalid_argument("Invalid simulation settings");
    }
    if (!world_) {
        const auto&    g    = simulation_.gravity_;
        const unsigned rate = 120u << simulation_.quality_;
        // A 25 mm drop on Earth hits at only 0.7 m/s. Permit small models to bounce
        // while keeping contacts near rest dissipative.
        world_ = std::make_shared<Nerion::PhysicsWorld>(Nerion::PhysicsWorldOptions{
            .gravity_          = {g[0] * .01f, g[1] * .01f, g[2] * .01f},
            .fixed_step_       = 1.f / rate,
            .max_substeps_     = rate / 24,
            .min_bounce_speed_ = .2f,
            // The default sleep radius (15 mm) can contain an entire small rebound.
            .sleep_speed_ = .001f
        });
        if (simulation_.ground_) {
            auto bed          = std::make_shared<Nerion::Group>();
            bed->position_.z_ = -.05f;
            Nerion::RigidBodyOptions floor;
            floor.motion_      = Nerion::RigidBodyOptions::Motion::STATIC;
            floor.friction_    = simulation_.friction_ * .01f;
            floor.restitution_ = simulation_.bounce_ * .01f;
            static_cast<void>(world_->AddBody(bed, Nerion::Collider::Box({100, 100, .1f}), floor));
        }
    }
    // Keep other colliders in place and leave their animation keys untouched.
    if (trial_ >= 0 && trial_ != index) {
        t.motion_.body_ = 1;
    }
    if (m.Baked() && trial_ < 0) {
        t.motion_.body_ = 2;
    }
    auto p = trial_ >= 0 ? base : m.Sample(0, base);
    if (index == trial_ && launch) {
        p = *launch;
    }
    t.proxy_ = std::make_shared<Nerion::Group>();
    SetProxy(*t.proxy_, p, center);
    const auto dims =
        glm::max(glm::abs(size * glm::vec3{p[6], p[7], p[8]}) * .001f, glm::vec3{.001f});
    const bool  ball   = m.shape_ == 1 || (!m.shape_ && sphere);
    const float radius = .5f * std::max({dims.x, dims.y, dims.z});
    if (index == trial_ && !launch) {
        // Project the rotated collision volume onto Z, including the offset mesh origin.
        const auto  rotation = glm::mat3(Nerion::Detail::LocalRotation(*t.proxy_));
        const float halfZ =
            ball ? radius
                 : .5f * (std::abs(rotation[0].z) * dims.x + std::abs(rotation[1].z) * dims.y +
                          std::abs(rotation[2].z) * dims.z);
        const float clearance =
            simulation_.ground_ ? std::max(0.f, halfZ - t.proxy_->position_.z_) : 0.f;
        p[2] += 1000.f * (std::clamp(1.4f * halfZ, .025f, .5f) + clearance);
        SetProxy(*t.proxy_, p, center);
    }
    const auto collider =
        ball ? Nerion::Collider::Sphere(radius) : Nerion::Collider::Box({dims.x, dims.y, dims.z});
    using Body = Nerion::RigidBodyOptions::Motion;
    Nerion::RigidBodyOptions body;
    body.motion_               = t.motion_.body_ == 0   ? Body::DYNAMIC
                                 : t.motion_.body_ == 1 ? Body::STATIC
                                                        : Body::KINEMATIC;
    body.mass_                 = m.mass_ * .01f;
    body.friction_             = m.friction_ * .01f;
    body.restitution_          = m.bounce_ * .01f;
    body.linear_damping_       = m.drag_ * .01f;
    body.angular_damping_      = m.spin_ * .01f;
    body.ccd_motion_threshold_ = .5f * std::min({dims.x, dims.y, dims.z});
    static_cast<void>(world_->AddBody(t.proxy_, collider, body));
    dynamics_ |= t.motion_.body_ == 0;
    t.cache_.push_back(p);
#endif
}

void Playback::CopyDrop(DropCurve& curve, int through) const {
    const auto it = tracks_.find(trial_);
    if (trial_ < 0 || it == tracks_.end()) {
        return;
    }
    // Transfer every solver sample, even when the display clock skipped a redraw.
    if (it->second.cache_.empty()) {
        return;
    }
    curve.launch_  = it->second.cache_.front();
    const int last = std::min({through, simulated_, DropCurve::kTicks});
    for (int i = curve.last_ + 1; i <= last; ++i) {
        curve.z_[i] = it->second.At(i)[2];
    }
    curve.last_ = last;
}

void Playback::Advance(int upper) {
#ifdef NXR_HAS_JOLT
    // Cache at a fixed 120 Hz independently of both document and display rates.
    // A seek in either direction reads the same poses. Only a new high-water
    // mark advances Jolt, at most one tick beyond the requested display time.
    const int stride = 120 / fps_;
    while (dynamics_ && simulated_ < upper) {
        ++simulated_;
        for (auto& [i, t] : tracks_) {
            if (t.proxy_ && t.motion_.body_ == 2) {
                const auto p = t.motion_.Sample(float(simulated_) / stride, t.original_);
                SetProxy(*t.proxy_, p, t.center_);
            }
        }
        world_->Step(1.f / 120);
        for (auto& [i, t] : tracks_) {
            if (t.proxy_ && t.motion_.body_ == 0) {
                const auto pose = FromProxy(*t.proxy_, t.cache_.front(), t.center_);
                // Resting bodies need just their last pose, even in long documents.
                if (pose != t.cache_.back()) {
                    const auto rest = t.cache_.back();
                    t.cache_.resize(simulated_, rest);
                    t.cache_.push_back(pose);
                }
            }
        }
    }
#endif
}

float Playback::Prepare(int frame, float subframe) {
    if (!dynamics_) {
        return 1.f;
    }
    const float time   = std::clamp(frame + subframe, 0.f, float(kLastFrame));
    const int   target = int(std::ceil(time * (120 / fps_)));
    if (target <= simulated_) {
        return 1.f;
    }
    using Clock         = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(4);
    do {
        Advance(simulated_ + 1);
        if (simulated_ >= target) {
            return 1.f;
        }
    } while (Clock::now() < deadline);
    return float(simulated_) / target;
}

void Playback::BakeThrough(int index, int end, MotionKeys& capture) {
    const auto it = tracks_.find(index);
    if (it == tracks_.end() || !it->second.proxy_ || it->second.motion_.body_ != 0 || trial_ >= 0 ||
        unsigned(end) > kLastFrame) {
        throw std::invalid_argument("Cannot bake this body");
    }
    using Clock         = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(4);
    for (int frame = int(capture.size()); frame <= end; ++frame) {
        const int tick = frame * (120 / fps_);
        Advance(tick);
        capture.emplace_hint(capture.end(), frame, it->second.At(tick));
        if (Clock::now() >= deadline) {
            break;
        }
    }
}

void Playback::Seek(int frame, float subframe, float trialWeight) {
    const float time = std::clamp(frame + subframe, 0.f, float(kLastFrame));
#ifdef NXR_HAS_JOLT
    const float tick  = time * (120 / fps_);
    const int   lower = int(tick), upper = int(std::ceil(tick));
    Advance(upper);
#endif
    for (auto& [i, t] : tracks_) {
#ifdef NXR_HAS_JOLT
        if (t.proxy_ && t.motion_.body_ == 0) {
            t.displayed_ = lower == upper
                               ? t.At(lower)
                               : Motion::BlendRigid(t.At(lower), t.At(upper), tick - lower);
            if (i == trial_ && trialWeight < 1) {
                // Ease into and out of an isolated drop without recording the return path.
                t.displayed_ = trialWeight <= 0
                                   ? t.original_
                                   : Motion::BlendRigid(t.original_, t.displayed_, trialWeight);
            }
        } else if (t.proxy_ && t.motion_.body_ == 1) {
            t.displayed_ = t.cache_.front();
        } else
#endif
        {
            t.displayed_ = t.motion_.Sample(time, t.original_);
        }
        Apply(*t.root_, t.displayed_);
    }
}
}
