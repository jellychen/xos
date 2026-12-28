/**
 * @file light-grip.cc
 * @brief Keep screen handles registered to projected world-space lamp geometry.
 */
#include "light-grip.h"
#include "light-gizmo.h"
#include "../scene/camera/axes.h"
#include "../scene/object-transform.h"

#include <algorithm>
#include <cmath>

namespace XOS::Nerion {

/**
 * @brief Invert the projected displacement along a single world-space axis.
 * @param motion Effective pointer displacement.
 * @return Positive scale or zero for an inward drag past the pivot.
 */
float LightGrip::Scale(glm::vec2 motion) const noexcept {
    const auto delta = glm::dot(motion, axis_) / std::max(1.f, glm::dot(axis_, axis_));
    return std::clamp((1.f + delta) / std::max(.0001f, 1.f - depth_ * delta), 0.f, 10000.f);
}

/**
 * @brief Derive handle positions from the same orientation and world target as the guide.
 * @param view Camera including any off-axis lens and view crop.
 * @return Projected icon and the grips available to the active light.
 */
std::optional<LightLayout> LightGizmo::Layout(const Detail::CameraViewport& view) const {
    using Role = LightGrip::Kind;
    using Kind = LightSource::Kind;
    if (!visible_ || view.size_.x_ <= 0 || view.size_.y_ <= 0) {
        return {};
    }
    const auto&     eye = view.pose_.eye_;
    const glm::vec3 origin{eye.x_, eye.y_, eye.z_};
    const auto      camera                = glm::transpose(Detail::CameraAxes(view.pose_));
    const auto [left, right, bottom, top] = view.bounds_;
    const auto project                    = [&](glm::vec3 world) -> std::optional<glm::vec3> {
        const auto p = camera * (world - origin);
        if (p.z < view.near_ || p.z > view.far_ || (!view.orthographic_ && p.z <= 0)) {
            return {};
        }
        const auto scale = view.orthographic_ ? 1.f : view.near_ / p.z;
        return glm::vec3{
            (p.x * scale - left) * view.size_.x_ / (right - left),
            (p.y * scale - top) * view.size_.y_ / (bottom - top),
            p.z};
    };
    const auto&     p = source_.position_;
    const auto&     t = source_.target_;
    const glm::vec3 position{p.x_, p.y_, p.z_}, target{t.x_, t.y_, t.z_};
    const auto      body = project(position);
    if (!selected_ && !body) {
        return {};
    }
    const glm::vec2 size{view.size_.x_, view.size_.y_};
    const auto      eyeSpace = camera * (position - origin);
    LightLayout     layout;
    if (body) {
        layout.center_ = glm::vec2(*body);
        layout.depth_  = body->z;
    }
    const auto tangent = [&](glm::vec3 direction) {
        auto slope = glm::vec2(direction);
        if (!view.orthographic_ && std::abs(eyeSpace.z) > 1.e-6f) {
            slope -= glm::vec2(eyeSpace) * (direction.z / eyeSpace.z);
        }
        return slope;
    };
    const glm::vec2 pixels{size.x / (right - left), size.y / (bottom - top)};
    if (source_.kind_ != Kind::POINT) {
        /*
         * Project the tangent at the emitter. This remains well-defined when the target is
         * behind the camera and accounts for an off-axis perspective view.
         */
        const auto beam  = camera * (target - position);
        const auto slope = tangent(beam);
        if (glm::length(slope) <= .035f * glm::length(beam)) {
            layout.facing_ = beam.z < 0 ? LightLayout::Facing::TOWARD : LightLayout::Facing::AWAY;
        } else {
            layout.direction_ = glm::normalize(slope * pixels);
        }
    }
    if (!selected_) {
        return layout;
    }

    /*
     * Keep an in-view icon registered to the Transformer. Inset only offscreen icons.
     */
    const glm::vec2 margin = glm::min(size * .25f, glm::vec2{14.f});
    const auto      offset = glm::vec2(eyeSpace.x, -eyeSpace.y);
    const auto bearing = glm::length(offset) > .00001f ? glm::normalize(offset) : glm::vec2{0, -1};
    const auto screen  = body ? layout.center_ : .5f * size + glm::length(size) * bearing;
    const auto anchor  = glm::clamp(screen, margin, size - margin);
    layout.center_     = anchor;
    layout.pinned_     = !body || anchor != screen;
    if (layout.pinned_) {
        layout.depth_ = view.near_;
    }
    const auto aim   = project(target);
    auto&      grips = layout.grips_;
    /*
     * Keep property grips off the positive translation axes and screen handle. The axes
     * shorten according to the angle between each world axis and the viewing ray.
     */
    std::array<glm::vec2, 3> arrows{};
    const float              radius = layout.pinned_ ? 0 : translation_radius_;
    if (radius > 0) {
        const auto ray = view.orthographic_ ? glm::vec3{0, 0, 1} : glm::normalize(eyeSpace);
        for (int i = 0; i < 3; ++i) {
            const auto  axis   = tangent(camera[i]) * pixels;
            const float length = glm::length(glm::cross(camera[i], ray));
            if (length >= .15f && glm::length(axis) > .0001f) {
                arrows[i] = glm::normalize(axis) * (length * radius);
            }
        }
    }
    const auto clearance = [&](glm::vec2 delta) {
        float gap = glm::distance(delta, glm::vec2{.792f, -.792f} * radius) - .08f * radius;
        for (const auto tip : arrows) {
            const float t = glm::dot(delta, tip) / std::max(1.f, glm::dot(tip, tip));
            gap           = std::min(gap, glm::length(delta - tip * std::clamp(t, 0.f, 1.f)));
        }
        return gap;
    };
    /*
     * Each axial handle stores its own signed projected radius and relative depth.
     * Skip coincident markers when an emitting rectangle is viewed edge-on.
     */
    const auto add =
        [&](int index, Role kind, const std::optional<glm::vec3>& pivot, glm::vec3 endpoint) {
            const auto tip = project(endpoint);
            if (!pivot || !tip) {
                return;
            }
            const glm::vec2 center(*tip);
            const auto      axis = center - glm::vec2(*pivot);
            if (glm::distance(center, anchor) < 22.f || clearance(center - anchor) < 14.f ||
                glm::length(axis) < 6.f || center.x < 10 || center.y < 10 ||
                center.x > size.x - 10 || center.y > size.y - 10) {
                return;
            }
            for (const auto& previous : grips) {
                if (previous && glm::distance(center, previous->center_) < 16.f) {
                    return;
                }
            }
            const auto depth = view.orthographic_ ? 0.f : (tip->z - pivot->z) / pivot->z;
            grips[index]     = LightGrip{kind, center, axis, depth};
        };
    if (source_.kind_ == Kind::SPOT) {
        const auto      axis = glm::normalize(target - position);
        const glm::vec3 ref  = std::abs(axis.z) < .99f ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
        const auto      u    = glm::normalize(glm::cross(axis, ref));
        const auto      v    = glm::cross(axis, u);
        const float     r    = glm::distance(position, target) * std::tan(source_.cone_);
        add(1, Role::CONE, aim, target + r * u);
        add(2, Role::CONE, aim, target - r * u);
        add(3, Role::CONE, aim, target + r * v);
        add(4, Role::CONE, aim, target - r * v);
    } else if (source_.kind_ == Kind::AREA) {
        const auto matrix = Detail::LocalTransform(*emitter_);
        const auto x      = glm::vec3(matrix[0]) * (.5f * source_.width_);
        const auto y      = glm::vec3(matrix[1]) * (.5f * source_.height_);
        add(1, Role::WIDTH, body, position + x);
        add(2, Role::WIDTH, body, position - x);
        add(3, Role::HEIGHT, body, position + y);
        add(4, Role::HEIGHT, body, position - y);
    }
    // Prefer stable slots across the screen center, including for end-on lights.
    const auto place = [&](int index, Role role, glm::vec2 axis) {
        constexpr std::array offsets{
            glm::vec2{-48,   0},
            glm::vec2{-36,  32},
            glm::vec2{-36, -32},
            glm::vec2{  0,  48},
            glm::vec2{ 36,  32},
            glm::vec2{ 48,   0},
            glm::vec2{ 36, -32},
            glm::vec2{  0, -48}
        };
        float best = -1;
        for (const auto delta : offsets) {
            const auto point = anchor + delta;
            if (point.x < 10 || point.y < 10 || point.x > size.x - 10 || point.y > size.y - 10) {
                continue;
            }
            float space = clearance(delta);
            for (const auto& grip : grips) {
                if (grip) {
                    const float gap = glm::distance(point, grip->center_);
                    if (gap < 18) {
                        space = -1;
                        break;
                    }
                    space = std::min(space, gap);
                }
            }
            if (space > best) {
                best         = space;
                grips[index] = LightGrip{role, point, axis, 0, true};
                if (best >= 20) {
                    break;
                }
            }
        }
    };
    if (source_.kind_ != Kind::POINT) {
        // Keep a target usable even looking straight down the beam or past the viewport.
        const glm::vec2 center = aim ? glm::vec2(*aim) : anchor;
        const bool      clear  = std::ranges::none_of(grips, [&](const auto& grip) {
            return grip && glm::distance(grip->center_, center) < 20.f;
        });
        if (clear && center.x >= 12 && center.y >= 12 && center.x <= size.x - 12 &&
            center.y <= size.y - 12 && glm::distance(center, anchor) > 26.f &&
            clearance(center - anchor) > 14.f) {
            grips[5] = LightGrip{Role::AIM, center, {}};
        } else {
            place(5, Role::AIM, {});
        }
    }
    place(0, Role::ENERGY, {1, 0});
    if (source_.kind_ == Kind::AREA) {
        if (!grips[1] && !grips[2]) {
            place(1, Role::WIDTH, {90, 0});
        }
        if (!grips[3] && !grips[4]) {
            place(3, Role::HEIGHT, {0, -90});
        }
    } else if (source_.kind_ == Kind::SPOT && !grips[1] && !grips[2] && !grips[3] && !grips[4]) {
        place(1, Role::CONE, {90, 0});
    }
    return layout;
}

/**
 * @brief Give small grips a generous logical hit radius without claiming the whole cone.
 * @param view Current projection.
 * @param point Pointer position in logical units.
 * @return Closest control inside its hit region.
 */
std::optional<LightGrip> LightGizmo::PickGrip(const Detail::CameraViewport& view, Vec2 point)
    const {
    if (!selected_) {
        return {};
    }
    const auto      layout = Layout(view);
    const glm::vec2 cursor{point.x_, point.y_};
    if (!layout || layout->Contains(point)) {
        return {};
    }
    std::optional<LightGrip> hit;
    float                    nearest = 11;
    for (const auto& grip : layout->grips_) {
        if (grip) {
            const float distance = glm::distance(grip->center_, cursor);
            if (distance <= nearest) {
                nearest = distance;
                hit     = grip;
            }
        }
    }
    return hit;
}

/**
 * @brief Intersect the cursor ray with the physical aperture plane in camera space.
 * @param view Current projection, including the off-center lens.
 * @param point Logical pointer sample.
 * @return A constraint at the nearest visible boundary within the pick tolerance.
 */
std::optional<LightGrip> LightGizmo::PickBoundary(const Detail::CameraViewport& view, Vec2 point)
    const {
    using Kind      = LightSource::Kind;
    using Role      = LightGrip::Kind;
    const bool spot = source_.kind_ == Kind::SPOT;
    if (!visible_ || !selected_ || (!spot && source_.kind_ != Kind::AREA) || view.size_.x_ <= 0 ||
        view.size_.y_ <= 0) {
        return {};
    }
    const auto  basis  = glm::transpose(Detail::CameraAxes(view.pose_));
    const auto& eye    = view.pose_.eye_;
    const auto& p      = source_.position_;
    const auto& t      = source_.target_;
    const auto  origin = basis * glm::vec3{p.x_ - eye.x_, p.y_ - eye.y_, p.z_ - eye.z_};
    const auto  beam   = basis * glm::vec3{t.x_ - p.x_, t.y_ - p.y_, t.z_ - p.z_};
    const auto  center = spot ? origin + beam : origin;
    const auto [left, right, bottom, top] = view.bounds_;
    const glm::vec2 pixel{(right - left) / view.size_.x_, (bottom - top) / view.size_.y_};
    const glm::vec2 cursor{point.x_, point.y_};
    const glm::vec2 xy    = glm::vec2{left, top} + pixel * cursor;
    const auto      start = view.orthographic_ ? glm::vec3{xy, 0} : glm::vec3{0};
    const auto      ray   = view.orthographic_ ? glm::vec3{0, 0, 1} : glm::vec3{xy / view.near_, 1};
    const auto      normal = glm::normalize(beam);
    const float     facing = glm::dot(ray, normal);
    if (std::abs(facing) < .001f || center.z < view.near_) {
        return {};
    }
    const float depth = glm::dot(center - start, normal) / facing;
    if (!(depth >= view.near_ && depth <= view.far_)) {
        return {};
    }
    const auto offset  = start + depth * ray - center;
    const auto project = [&](glm::vec3 q) {
        const float scale = view.orthographic_ ? 1.f : view.near_ / q.z;
        return (glm::vec2(q) * scale - glm::vec2{left, top}) / pixel;
    };
    float                    nearest = 6.f;
    std::optional<LightGrip> hit;
    const auto               test = [&](Role kind, glm::vec3 base, glm::vec3 tip) {
        if (tip.z < view.near_ || tip.z > view.far_ || base.z < view.near_) {
            return;
        }
        const auto screen   = project(tip);
        const auto axis     = screen - project(base);
        const auto distance = glm::distance(screen, cursor);
        if (distance <= nearest && glm::length(axis) >= 8.f) {
            nearest = distance;
            hit =
                LightGrip{kind, screen, axis, view.orthographic_ ? 0.f : (tip.z - base.z) / base.z};
        }
    };
    if (spot) {
        if (glm::length(offset) > 0) {
            const auto radius = glm::length(beam) * std::tan(source_.cone_);
            test(Role::CONE, center, center + radius * glm::normalize(offset));
        }
    } else {
        const auto  local = Detail::LocalTransform(*emitter_);
        const auto  u     = basis * glm::vec3(local[0]);
        const auto  v     = basis * glm::vec3(local[1]);
        const float w = source_.width_ * .5f, h = source_.height_ * .5f;
        const float x = glm::dot(offset, u), y = glm::dot(offset, v);
        const auto  side = center + std::clamp(y, -h, h) * v;
        const auto  edge = center + std::clamp(x, -w, w) * u;
        test(Role::WIDTH, side, side + std::copysign(w, x) * u);
        test(Role::HEIGHT, edge, edge + std::copysign(h, y) * v);
    }
    return hit;
}
}
