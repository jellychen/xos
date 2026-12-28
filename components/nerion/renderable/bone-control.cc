/**
 * @file bone-control.cc
 * @brief One coordinate path for orthographic and perspective drawing, picking and painting.
 */
#include "bone-control.h"
#include "../scene/camera/axes.h"
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace XOS::Nerion {
namespace {
glm::vec3 Eye(const Detail::CameraViewport& v) {
    const auto e = v.pose_.eye_;
    return {e.x_, e.y_, e.z_};
}
}

std::optional<glm::vec2>
BoneControl::Project(const Detail::CameraViewport& v, const glm::mat4& m, glm::vec3 p) {
    const auto q =
        glm::transpose(Detail::CameraAxes(v.pose_)) * (glm::vec3(m * glm::vec4(p, 1)) - Eye(v));
    if (!(q.z >= v.near_ && q.z <= v.far_)) {
        return {};
    }
    auto [l, r, b, t] = v.bounds_;
    float ratio       = v.orthographic_ ? 1.f : v.near_ / q.z;
    return glm::vec2{
        (q.x * ratio - l) * v.size_.x_ / (r - l), (t - q.y * ratio) * v.size_.y_ / (t - b)};
}

BoneControl::Ray
BoneControl::LocalRay(const Detail::CameraViewport& v, const glm::mat4& m, glm::vec2 p) {
    auto axes         = glm::dmat3(Detail::CameraAxes(v.pose_));
    auto [l, r, b, t] = v.bounds_;
    auto offset =
        axes * glm::dvec3(l + (r - l) * p.x / v.size_.x_, t + (b - t) * p.y / v.size_.y_, 0);
    const auto inverse   = glm::inverse(glm::dmat4(m));
    auto       eye       = glm::dvec3(Eye(v)) + (v.orthographic_ ? offset : glm::dvec3(0));
    auto       direction = v.orthographic_ ? axes[2] : axes[2] * double(v.near_) + offset;
    return {
        glm::dvec3(inverse * glm::dvec4(eye, 1)), glm::normalize(glm::dmat3(inverse) * direction)};
}

glm::dvec3 BoneControl::Travel(
    const Detail::CameraViewport& v,
    const glm::mat4&              m,
    glm::vec3                     anchor,
    glm::vec2                     pixels) {
    auto axes              = Detail::CameraAxes(v.pose_);
    auto [l, r, b, t]      = v.bounds_;
    auto             depth = glm::dot(axes[2], glm::vec3(m * glm::vec4(anchor, 1)) - Eye(v));
    const double     scale = v.orthographic_ ? 1 : depth / v.near_;
    const glm::dvec3 delta(pixels.x * (r - l) / v.size_.x_, pixels.y * (b - t) / v.size_.y_, 0);
    return glm::inverse(glm::dmat3(m)) * glm::dmat3(axes) * delta * scale;
}

glm::mat3 BoneControl::RestBasis(glm::vec3 head, glm::vec3 tail, float roll) {
    auto      dir = glm::normalize(tail - head);
    float     xz  = std::hypot(dir.x, dir.z);
    glm::mat4 basis(1);
    if (xz > 0) {
        basis = glm::rotate(basis, std::atan2(xz, dir.y), glm::vec3(dir.z / xz, 0, -dir.x / xz));
    } else if (dir.y < 0) {
        basis[0][0] = basis[1][1] = -1;
    }
    return glm::mat3(glm::rotate(basis, roll, glm::vec3(0, 1, 0)));
}

bool BoneControl::Arc::Visible(size_t end) const {
    if (end == 0 || end >= points_.size()) {
        return false;
    }
    const auto mid = .5f * (points_[end - 1] + points_[end]);
    // Leave room for the joint handle when a ring is nearly edge-on.
    return mid.z >= 0 && glm::dot(glm::vec2(mid), glm::vec2(mid)) >= 12.f * 12.f;
}

std::array<BoneControl::Arc, 3> BoneControl::Rings(
    const Detail::CameraViewport& view,
    const glm::mat4&              world) const {
    std::array<Arc, 3> arcs{};
    const glm::mat3    camera = glm::transpose(Detail::CameraAxes(view.pose_));
    glm::vec3          center = glm::vec3(world * glm::vec4(head_, 1));
    auto               towardsEye =
        view.orthographic_ ? -glm::vec3(0, 0, 1) : glm::normalize(camera * (Eye(view) - center));
    for (int axis = 0; axis < 3; ++axis) {
        const auto normal  = glm::normalize(camera * glm::mat3(world) * basis_[axis]);
        const auto tangent = glm::normalize(camera * glm::mat3(world) * basis_[(axis + 1) % 3]);
        const auto y       = glm::normalize(glm::cross(normal, tangent));
        const auto x       = glm::cross(y, normal);
        // Keep a circle complete when viewing its plane almost straight on.
        const bool faceOn = std::abs(glm::dot(normal, towardsEye)) > .995f;
        for (int n = 0; n <= 64; ++n) {
            float angle           = 6.2831853f * n / 64;
            auto  d               = x * std::cos(angle) + y * std::sin(angle);
            arcs[axis].points_[n] = {
                d.x * kRingRadius, -d.y * kRingRadius, faceOn ? 0.f : glm::dot(d, towardsEye)};
        }
    }
    return arcs;
}

std::array<BoneControl::Arrow, 3> BoneControl::Arrows(
    const Detail::CameraViewport& view,
    const glm::mat4&              world,
    const glm::mat3&              basis) const {
    std::array<Arrow, 3> handles{};
    const auto           camera = glm::transpose(Detail::CameraAxes(view.pose_));
    const auto           pivot  = camera * (glm::vec3(world * glm::vec4(head_, 1)) - Eye(view));
    const auto [l, r, b, t]     = view.bounds_;
    const float scale           = view.orthographic_ ? 1.f : view.near_ / pivot.z;
    for (int i = 0; i < 3; ++i) {
        auto axis = camera * glm::mat3(world) * basis[i];
        // The projected derivative accounts for depth changes in off-axis perspective views.
        glm::vec2 screen = glm::vec2(axis);
        if (!view.orthographic_) {
            screen -= glm::vec2(pivot) * (axis.z / pivot.z);
        }
        if (glm::length(screen) < .08f * glm::length(axis)) {
            continue;
        }
        screen *= scale * glm::vec2(view.size_.x_ / (r - l), -view.size_.y_ / (t - b));
        float pixels = glm::length(screen);
        if (pixels > 1e-6f) {
            handles[i] = {screen / pixels, pixels};
        }
    }
    return handles;
}

std::array<glm::vec2, 3> BoneControl::ScaleHandles(
    const Detail::CameraViewport& view,
    const glm::mat4&              world) const {
    // Evaluate the projected derivative at the root in the posed local basis.
    auto                     axes = Arrows(view, world, basis_);
    std::array<glm::vec2, 3> offsets{};
    for (int i = 0; i < 3; ++i) {
        offsets[i] = axes[i].direction_ * kArrowLength;
    }
    auto a = Project(view, world, head_), b = Project(view, world, tail_);
    if (a && b && glm::distance(*a, *b) > 1.f) {
        auto ab    = *b - *a;
        offsets[1] = glm::normalize(ab) * std::max(32.f, glm::length(ab));
        // The long axis must remain accessible even when a side handle projects over it.
        for (int i : {0, 2}) {
            if (glm::distance(offsets[i], offsets[1]) < 16.f) {
                offsets[i] *= .6f;
            }
        }
    }
    return offsets;
}

BoneControl::Shape BoneControl::Widget(glm::vec2 a, glm::vec2 b) const {
    const float length = glm::distance(a, b);
    auto        y      = length > .01f ? (b - a) / length : glm::vec2(0, -1);
    auto        x      = glm::vec2(-y.y, y.x);
    auto        form   = style_.form_;
    if (form == Form::AUTO) {
        form = parent_ < 0 ? Form::MASTER : Form::LIMB;
    }
    const bool  root   = form == Form::MASTER;
    auto        center = .5f * (a + b) + y * (style_.shift_ * .01f * std::max(length, 24.f));
    const float scale  = style_.size_ * .01f;
    float       half   = std::max(8.f, length * .39f);
    float       width =
        root ? std::clamp(length * .40f, 15.f, 44.f) : std::clamp(length * .18f, 7.f, 20.f);
    float radius = root ? std::min(half, 8.f) : std::min(half, width);
    Shape result;
    if (form == Form::HEAD || form == Form::CHEST || form == Form::FOOT) {
        if (form == Form::FOOT) {
            center += .39f * (b - a);
            half  = std::clamp(length * .24f, 14.f, 30.f);
            width = half * .64f;
        } else {
            half  = std::clamp(length * .47f, 12.f, 58.f);
            width = form == Form::HEAD ? half : half * 1.65f;
            if (form == Form::CHEST) {
                half *= .6f;
            }
        }
        for (int i = 0; i < 32; ++i) {
            const float t = i * .19634954f;
            float       u = std::cos(t), v = std::sin(t);
            if (form == Form::FOOT) {
                u *= 1.f + .31f * v;
            }
            result.rim_[i] = center + scale * (x * (width * u) + y * (half * v));
        }
        return result;
    }
    if (form == Form::PELVIS || form == Form::HAND) {
        half  = std::clamp(length * .38f, 11.f, 38.f);
        width = half * (form == Form::HAND ? .72f : 1.65f);
        if (form == Form::PELVIS) {
            half *= .67f;
        }
        radius = std::min(half, form == Form::HAND ? width * .65f : 6.f);
    }
    for (int i = 0; i < 32; ++i) {
        const int   quadrant = i / 8;
        const float angle    = (quadrant + (i % 8) / 7.f) * 1.57079633f;
        float       u        = (quadrant == 0 || quadrant == 3 ? 1 : -1) * (width - radius);
        float       v        = (quadrant < 2 ? 1 : -1) * (half - radius);
        u += radius * std::cos(angle);
        v += radius * std::sin(angle);
        if (form == Form::HAND || form == Form::PELVIS) {
            u *= 1.f + (v / half) * .21f;
        }
        result.rim_[i] = center + scale * (x * u + y * v);
    }
    return result;
}

float BoneControl::Shape::Distance(glm::vec2 p) const {
    float best   = 1.e12f;
    bool  inside = true;
    for (int i = 0; i < 32; ++i) {
        const auto d = rim_[(i + 1) % 32] - rim_[i];
        const auto q = p - rim_[i];
        inside &= d.x * q.y - d.y * q.x <= .0001f;
        float t = glm::clamp(glm::dot(q, d) / std::max(.0001f, glm::dot(d, d)), 0.f, 1.f);
        auto  v = q - d * t;
        best    = std::min(best, glm::dot(v, v));
    }
    return inside ? 0.f : std::sqrt(best);
}

BoneControl::Hit BoneControl::Pick(
    std::span<const BoneControl>  bones,
    int                           active,
    bool                          pose,
    const Detail::CameraViewport& v,
    const glm::mat4&              m,
    glm::vec2                     p,
    Tool                          tool) {
    Hit   hit;
    float best = 1e6f;
    for (int i = 0; i < int(bones.size()); ++i) {
        auto& bone = bones[i];
        if (bone.hidden_) {
            continue;
        }
        auto a = Project(v, m, bone.head_), b = Project(v, m, bone.tail_);
        if (!a || !b) {
            continue;
        }
        const auto test = [&](float d, Part part, float priority, float threshold) {
            const float score = d + priority + (i == active ? 0 : 1.5f);
            if (d <= threshold && score < best) {
                best = score;
                hit  = {i, part, *a};
            }
        };
        if (pose && !bone.configure_ && bone.pole_) {
            if (auto g = Project(v, m, *bone.pole_)) {
                test(glm::distance(p, *g), POLE, -14, 12);
            }
        }
        if (pose && !bone.configure_ && bone.goal_) {
            if (auto g = Project(v, m, *bone.goal_)) {
                test(glm::distance(p, *g), GOAL, -16, 12);
            }
        }
        test(glm::distance(p, *b), TAIL, 0, 9);
        test(glm::distance(p, *a), HEAD, 0, 9);
        auto ab = *b - *a;
        auto u  = glm::clamp(glm::dot(p - *a, ab) / std::max(.001f, glm::dot(ab, ab)), 0.f, 1.f);
        test(glm::distance(p, *a + ab * u), SHAFT, 11, 10);
        if (pose && bone.widget_) {
            test(bone.Widget(*a, *b).Distance(p), SHAFT, 10, 5);
        }
        if (!pose || i != active || bone.configure_) {
            continue;
        }
        const auto resolved = bone.Resolve(tool);
        if (resolved == Tool::SCALE || (bone.widget_ && !bone.goal_)) {
            const auto offsets = bone.ScaleHandles(v, m);
            for (int axis : {1, 0, 2}) {
                if (axis != 1 && resolved != Tool::SCALE) {
                    continue;
                }
                const auto  d   = offsets[axis];
                const float len = glm::length(d);
                if (len < 1.f) {
                    continue;
                }
                float distance = glm::distance(p, *a + d);
                if (distance <= 10 && distance - 12 < best) {
                    best = distance - 12;
                    hit  = {i, SCALE_HANDLE, *a, axis, d / len, len};
                }
            }
        }
        if (resolved == Tool::MOVE) {
            BoneControl anchor;
            anchor.head_ = bone.goal_.value_or(bone.head_);
            a            = Project(v, m, anchor.head_);
            if (!a) {
                continue;
            }
            auto arrows = anchor.Arrows(v, m);
            for (int axis = 0; axis < 3; ++axis) {
                const auto& arrow = arrows[axis];
                if (!arrow.pixels_per_unit_) {
                    continue;
                }
                float t = glm::dot(p - *a, arrow.direction_);
                if (t < 12) {
                    continue;
                }
                float distance = glm::length(p - *a - arrow.direction_ * std::min(t, kArrowLength));
                if (distance <= 7 && distance + 3 < best) {
                    hit  = {i, ARROW, *a, axis, arrow.direction_, arrow.pixels_per_unit_};
                    best = distance + 3;
                }
            }
        }
        if (resolved == Tool::ROTATE) {
            const float d = std::abs(glm::distance(p, *a) - kViewRadius);
            if (d <= 5 && d + 4 < best) {
                best = d + 4;
                hit  = {i, VIEW_RING, *a};
            }
            auto arcs = bone.Rings(v, m);
            for (int axis = 0; axis < 3; ++axis) {
                const auto& path = arcs[axis].points_;
                for (size_t n = 1; n < path.size(); ++n) {
                    if (!arcs[axis].Visible(n)) {
                        continue;
                    }
                    auto  start   = *a + glm::vec2(path[n - 1]);
                    auto  tangent = glm::vec2(path[n] - path[n - 1]);
                    float u       = glm::clamp(
                        glm::dot(p - start, tangent) / std::max(.001f, glm::dot(tangent, tangent)),
                        0.f,
                        1.f);
                    float distance = glm::distance(p, start + tangent * u);
                    float score    = distance + 4;
                    if (distance <= 6 && score < best && glm::length(tangent) > .15f) {
                        hit  = {i, RING, *a, axis, glm::normalize(tangent)};
                        best = score;
                    }
                }
            }
        }
    }
    return hit;
}
}
