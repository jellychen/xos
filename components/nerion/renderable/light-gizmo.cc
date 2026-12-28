/**
 * @file light-gizmo.cc
 * @brief Emit native PBR lights and device-independent, antialiased helper strokes.
 */
#include "light-gizmo.h"
#include "guide-frame.h"
#include "light-badge.h"
#include "../scene/geometry.h"
#include "../scene/light/directional.h"
#include "../scene/light/point.h"
#include "../scene/light/rect-area.h"
#include "../scene/object-transform.h"
#include "../scene/light/spot.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {
namespace {
using Edges         = std::vector<LineSegment>;
using Kind          = LightSource::Kind;
constexpr float kPi = std::numbers::pi_v<float>;

/** @brief Append a separate stroke between two points in the same space. */
void Edge(Edges& edges, glm::vec3 a, glm::vec3 b) {
    edges.push_back({
        .start_ = {a.x, a.y, a.z},
          .end_ = {b.x, b.y, b.z}
    });
}

/**
 * @brief Build a ring in an arbitrary basis with an exact seam.
 * @param edges Output line list.
 * @param center Ring center.
 * @param u First radius vector.
 * @param v Perpendicular radius vector.
 * @param segments Extra samples for large projected cones.
 */
void Ring(Edges& edges, glm::vec3 center, glm::vec3 u, glm::vec3 v, int segments = 32) {
    auto last = center + u;
    for (int i = 1; i <= segments; ++i) {
        const float angle = (i % segments) * (2.f * kPi / segments);
        const auto  next  = center + std::cos(angle) * u + std::sin(angle) * v;
        Edge(edges, last, next);
        last = next;
    }
}

/**
 * @brief Construct one 22-point icon in camera-facing logical coordinates.
 * @param kind Type of light to distinguish even without the selection guide.
 * @return Reusable immutable wide-line geometry.
 */
std::shared_ptr<const Geometry> MakeSymbol(Kind kind) {
    Edges edges;
    if (kind == Kind::POINT) {
        // Distinguish the bulb from the smaller sun used to scrub brightness.
        glm::vec3 previous{};
        for (int i = 0; i <= 32; ++i) {
            const float     angle = (30.f - i * (240.f / 32.f)) * kPi / 180.f;
            const glm::vec3 next{7.6f * std::cos(angle), -3.4f + 7.6f * std::sin(angle), 0};
            if (i) {
                Edge(edges, previous, next);
            }
            previous = next;
        }
        for (float side : {-1.f, 1.f}) {
            Edge(edges, {side * 6.58f, .4f, 0}, {side * 3.7f, 5, 0});
        }
        Edge(edges, {-3.7f, 5, 0}, {3.7f, 5, 0});
        Edge(edges, {-3.2f, 8.5f, 0}, {3.2f, 8.5f, 0});
        Edge(edges, {-1.3f, 11.5f, 0}, {1.3f, 11.5f, 0});
    } else if (kind == Kind::SPOT) {
        // Tapered housing, emitting lip and a widening fan of light.
        Edge(edges, {-3, -10, 0}, {3, -10, 0});
        for (float side : {-1.f, 1.f}) {
            Edge(edges, {3 * side, -10, 0}, {7 * side, -1, 0});
            Edge(edges, {6 * side, 3, 0}, {10 * side, 10, 0});
        }
        Edge(edges, {-7, -1, 0}, {7, -1, 0});
        Edge(edges, {0, 3, 0}, {0, 11, 0});
    } else if (kind == Kind::AREA) {
        Edge(edges, {-10, -8, 0}, {10, -8, 0});
        Edge(edges, {-10, -2, 0}, {10, -2, 0});
        for (float side : {-1.f, 1.f}) {
            Edge(edges, {10 * side, -8, 0}, {10 * side, -2, 0});
            Edge(edges, {8 * side, 2, 0}, {8 * side, 6, 0});
            Edge(edges, {0, 11, 0}, {3.5f * side, 7, 0});
        }
        Edge(edges, {0, 1, 0}, {0, 11, 0});
    } else {
        for (float dx : {-7.f, 0.f, 7.f}) {
            Edge(edges, {dx, -9, 0}, {dx, 8, 0});
            Edge(edges, {dx, 8, 0}, {dx - 2.5f, 4, 0});
            Edge(edges, {dx, 8, 0}, {dx + 2.5f, 4, 0});
        }
    }
    return std::make_shared<Geometry>(std::move(edges));
}

/**
 * @brief Indicate an end-on beam with a dot or cross inside the source silhouette.
 * @param kind Source type.
 * @param toward True when the beam points toward the viewer.
 * @return Fixed-size view-aligned strokes, cached separately for each type and sign.
 */
std::shared_ptr<const Geometry> AxialSymbol(Kind kind, bool toward) {
    Edges edges;
    if (kind == Kind::AREA) {
        for (float side : {-1.f, 1.f}) {
            Edge(edges, {-10, 8 * side, 0}, {10, 8 * side, 0});
            Edge(edges, {10 * side, -8, 0}, {10 * side, 8, 0});
        }
    } else {
        Ring(edges, {}, {10, 0, 0}, {0, 10, 0});
        if (kind == Kind::SPOT) {
            Ring(edges, {}, {7, 0, 0}, {0, 7, 0});
        }
    }
    if (toward) {
        Ring(edges, {}, {1, 0, 0}, {0, 1, 0}, 8);
    } else {
        Edge(edges, {-3, -3, 0}, {3, 3, 0});
        Edge(edges, {-3, 3, 0}, {3, -3, 0});
    }
    return std::make_shared<Geometry>(std::move(edges));
}

/**
 * @brief Shared unit contours. Animated extents only change the placement matrix.
 * @param kind Physical emitter type.
 * @return Aperture perimeter in the local XY plane.
 */
std::shared_ptr<const Geometry> Aperture(Kind kind) {
    static const auto circle = [] {
        Edges edges;
        Ring(edges, {}, {1, 0, 0}, {0, 1, 0}, 192);
        return std::make_shared<Geometry>(std::move(edges));
    }();
    static const auto panel = [] {
        Edges edges;
        for (float side : {-1.f, 1.f}) {
            Edge(edges, {side, -1, 0}, {side, 1, 0});
            Edge(edges, {-1, side, 0}, {1, side, 0});
        }
        return std::make_shared<Geometry>(std::move(edges));
    }();
    return kind == Kind::SPOT ? circle : panel;
}

/** @brief Immutable dashed circle for the soft inner edge of a spotlight. */
const std::shared_ptr<const Geometry>& Penumbra() {
    static const std::shared_ptr<const Geometry> rim = [] {
        Edges      edges;
        const auto point = [](float i) {
            const float a = i * (2 * kPi / 96);
            return glm::vec3{std::cos(a), std::sin(a), 0};
        };
        for (int i = 0; i < 96; ++i) {
            Edge(edges, point(i), point(i + .42f));
        }
        return std::make_shared<Geometry>(std::move(edges));
    }();
    return rim;
}

/** @brief Unit line used both in screen space and for the two sides of the spot. */
const std::shared_ptr<const Geometry>& Segment() {
    static const std::shared_ptr<const Geometry> unit = [] {
        Edges path;
        Edge(path, {}, {1, 0, 0});
        return std::make_shared<Geometry>(std::move(path));
    }();
    return unit;
}

}

/**
 * @brief Use the same physical nodes and uniform packing for every device.
 * @param source World-space light settings.
 */
LightGizmo::LightGizmo(const LightSource& source) : source_(source), tint_(source.color_) {
    const auto& p = source.position_;
    if (!std::isfinite(p.x_) || !std::isfinite(p.y_) || !std::isfinite(p.z_) ||
        !std::isfinite(source.intensity_) || source.intensity_ < 0 ||
        !std::isfinite(source.cone_) || !(source.penumbra_ >= 0 && source.penumbra_ <= 1) ||
        !std::isfinite(tint_.r_) || !std::isfinite(tint_.g_) || !std::isfinite(tint_.b_)) {
        throw std::invalid_argument("Invalid editor light");
    }
    const float cone = std::clamp(source.cone_, .001f, kPi / 2 - .001f);
    source_.cone_    = cone;
    if (source.kind_ == Kind::POINT) {
        emitter_ = std::make_shared<PointLight>(tint_, source.intensity_);
    } else if (source.kind_ == Kind::SPOT) {
        auto spot =
            std::make_shared<SpotLight>(tint_, source.intensity_, 0, cone, source.penumbra_);
        spot->target_ = source.target_;
        emitter_      = std::move(spot);
    } else if (source.kind_ == Kind::AREA) {
        if (!(source.width_ > 0 && source.height_ > 0 &&
              std::isfinite(source.width_ * source.height_))) {
            throw std::invalid_argument("Invalid light rectangle");
        }
        auto area = std::make_shared<RectAreaLight>(
            tint_, source.intensity_, source.width_, source.height_);
        area->position_ = p;
        area->LookAt(source.target_.x_, source.target_.y_, source.target_.z_);
        emitter_ = std::move(area);
    } else {
        auto sun     = std::make_shared<DirectionalLight>(tint_, source.intensity_);
        sun->target_ = source.target_;
        emitter_     = std::move(sun);
    }
    emitter_->position_     = p;
    static const auto point = MakeSymbol(Kind::POINT);
    static const auto spot  = MakeSymbol(Kind::SPOT);
    static const auto sun   = MakeSymbol(Kind::DIRECTIONAL);
    static const auto area  = MakeSymbol(Kind::AREA);
    symbol_                 = source.kind_ == Kind::POINT  ? point
                              : source.kind_ == Kind::SPOT ? spot
                              : source.kind_ == Kind::AREA ? area
                                                           : sun;
    if (source.kind_ == Kind::POINT) {
        return;
    }
    const auto&     t = source.target_;
    const glm::vec3 origin{p.x_, p.y_, p.z_}, beam{t.x_ - p.x_, t.y_ - p.y_, t.z_ - p.z_};
    const auto      length = glm::length(beam);
    if (!(length > 0 && std::isfinite(length))) {
        throw std::invalid_argument("Light aim requires distinct finite endpoints");
    }
    if (source.kind_ == Kind::SPOT || source.kind_ == Kind::AREA) {
        aim_ = Aperture(source.kind_);
    }
    if (source.kind_ == Kind::SPOT) {
        const auto      axis   = beam / length;
        const glm::vec3 ref    = std::abs(axis.z) < .99f ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
        const auto      u      = glm::normalize(glm::cross(axis, ref));
        const float     radius = length * std::tan(cone);
        aperture_[0]           = glm::vec4(u * radius, 0);
        aperture_[1]           = glm::vec4(glm::cross(axis, u) * radius, 0);
        aperture_[2]           = glm::vec4(axis, 0);
        aperture_[3]           = glm::vec4(origin + beam, 1);
    } else if (source.kind_ == Kind::AREA) {
        aperture_ = Detail::LocalTransform(*emitter_);
        aperture_[0] *= .5f * source.width_;
        aperture_[1] *= .5f * source.height_;
    }
    static const auto dashed = [] {
        Edges         lines;
        constexpr int count = 32;
        for (int i = 0; i < count; ++i) {
            Edge(lines, {float(i) / count, 0, 0}, {(i + .52f) / count, 0, 0});
        }
        return std::make_shared<Geometry>(std::move(lines));
    }();
    guides_  = dashed;
    beam_[0] = glm::vec4(beam, 0);
    beam_[3] = glm::vec4(origin, 1);
}

/**
 * @brief Fit the complete emitter, including a tilted area plane or the spot rim.
 * @return Exact axis-aligned bounds for the beam and its target.
 */
std::array<glm::vec3, 2> LightGizmo::WorldBounds() const noexcept {
    const auto&     p = source_.position_;
    const auto&     t = source_.target_;
    const glm::vec3 from{p.x_, p.y_, p.z_}, to{t.x_, t.y_, t.z_};
    auto            lower = glm::min(from, to);
    auto            upper = glm::max(from, to);
    if (aim_) {
        const glm::vec3 u{aperture_[0]}, v{aperture_[1]}, center{aperture_[3]};
        const auto      reach =
            source_.kind_ == Kind::SPOT ? glm::sqrt(u * u + v * v) : glm::abs(u) + glm::abs(v);
        lower = glm::min(lower, center - reach);
        upper = glm::max(upper, center + reach);
    }
    return {lower, upper};
}

/**
 * @brief Keep the physical light and helper tint synchronized throughout a live scrub.
 * @param tint Linear RGB color.
 * @param intensity Light strength in the current emitter's units.
 * @throws std::invalid_argument If the supplied radiance is invalid.
 */
void LightGizmo::SetRadiance(Color tint, float intensity) {
    if (!std::isfinite(intensity) || intensity < 0 || !std::isfinite(tint.r_) ||
        !std::isfinite(tint.g_) || !std::isfinite(tint.b_)) {
        throw std::invalid_argument("Invalid light radiance");
    }
    source_.color_     = tint;
    source_.intensity_ = intensity;
    tint_              = tint;
    const auto update  = [&](auto& light) {
        light.color_     = tint;
        light.intensity_ = intensity;
    };
    if (auto* point = dynamic_cast<PointLight*>(emitter_.get())) {
        update(*point);
    } else if (auto* spot = dynamic_cast<SpotLight*>(emitter_.get())) {
        update(*spot);
    } else if (auto* area = dynamic_cast<RectAreaLight*>(emitter_.get())) {
        update(*area);
    } else {
        update(static_cast<DirectionalLight&>(*emitter_));
    }
}

/**
 * @brief Use the symbol's true center even when its light is outside the viewport.
 * @param point Pointer in logical pixels.
 * @return Whether the pointer is within the circular body.
 */
bool LightLayout::Contains(Vec2 point) const noexcept {
    const auto delta = center_ - glm::vec2{point.x_, point.y_};
    return glm::dot(delta, delta) <= LightGizmo::kSymbolRadius * LightGizmo::kSymbolRadius;
}

/**
 * @brief Test the icon disk without letting a cone claim clicks on the object.
 * @param view Camera snapshot used to draw the icon.
 * @param point View-local pointer.
 * @return Positive depth on a hit.
 */
std::optional<float> LightGizmo::Hit(const Detail::CameraViewport& view, Vec2 point) const {
    const auto layout = Layout(view);
    if (layout && layout->Contains(point)) {
        return layout->depth_;
    }
    return {};
}

/**
 * @brief Submit world guides first, then a dark keyline and a bright center stroke.
 * @param frame Current render pass.
 * @param opacity Opacity of the containing guide layers.
 */
void LightGizmo::Record(const Detail::GuideFrame& frame, float opacity) const {
    const auto layout = Layout(frame.view_);
    if (!layout) {
        return;
    }
    LineMaterial style;
    style.antialias_   = true;
    style.fog_         = false;
    style.depth_write_ = false;
    style.depth_test_  = false;
    using Badge        = Detail::LightBadge;
    constexpr Color gold{1, .62f, .19f, 1};
    constexpr Color ink{.006f, .006f, .008f, 1};
    const auto      center = layout->center_;
    if (selected_) {
        const auto outline = [&](const auto& path, const auto& transform, float alpha) {
            style.color_ = ink;
            style.width_ = 2.45f;
            frame.Stroke(path, transform, style, opacity * alpha * .56f);
            style.color_ = gold;
            style.width_ = 1.12f;
            frame.Stroke(path, transform, style, opacity * alpha);
        };
        if (guides_) {
            outline(guides_, frame.projection_ * beam_, .68f);
        }
        if (aim_) {
            auto contour = frame.projection_ * aperture_;
            if (source_.kind_ == Kind::AREA) {
                Detail::DrawLightPanel(frame, contour, opacity);
            }
            outline(aim_, contour, .92f);
            if (source_.kind_ == Kind::SPOT && source_.penumbra_ > 0 && source_.penumbra_ < 1) {
                const float ratio =
                    std::tan(source_.cone_ * (1 - source_.penumbra_)) / std::tan(source_.cone_);
                contour[0] *= ratio;
                contour[1] *= ratio;
                style.width_ = 1.f;
                frame.Stroke(Penumbra(), contour, style, opacity * .55f);
            }
        }
        // Only the two silhouette generators bound a projected spot. A view from
        // inside the cone sees the aperture itself, with no crossing support lines.
        if (source_.kind_ == Kind::SPOT) {
            const auto&     p    = source_.position_;
            const auto&     t    = source_.target_;
            const auto&     eye  = frame.view_.pose_.eye_;
            const auto&     look = frame.view_.pose_.forward_;
            const glm::vec3 origin{p.x_, p.y_, p.z_}, beam{t.x_ - p.x_, t.y_ - p.y_, t.z_ - p.z_};
            const auto      axis    = glm::normalize(beam);
            const auto      sight   = frame.view_.orthographic_
                                          ? glm::vec3{-look.x_, -look.y_, -look.z_}
                                          : glm::vec3{eye.x_ - p.x_, eye.y_ - p.y_, eye.z_ - p.z_};
            const float     axial   = glm::dot(sight, axis);
            const auto      radial  = sight - axis * axial;
            const float     slope   = std::tan(source_.cone_);
            const float     tangent = slope * axial;
            if (glm::length(radial) > std::abs(tangent)) {
                const auto  u = glm::normalize(radial);
                const float c = tangent / glm::length(radial);
                const auto  v = std::sqrt(std::max(0.f, 1 - c * c)) * glm::cross(axis, u);
                style.width_  = 1.f;
                style.color_  = gold;
                for (float side : {-1.f, 1.f}) {
                    auto matrix = frame.projection_;
                    matrix[0]   = frame.projection_ *
                                glm::vec4(beam + glm::length(beam) * slope * (c * u + side * v), 0);
                    matrix[3] = frame.projection_ * glm::vec4(origin, 1);
                    frame.Stroke(Segment(), matrix, style, opacity * .42f);
                }
            }
        }
        if (const auto& energy = layout->grips_[0]) {
            const auto delta     = energy->center_ - center;
            auto       connector = frame.Placement(center);
            connector[0]         = connector[0] * delta.x + connector[1] * delta.y;
            outline(Segment(), connector, .55f);
        }
        static const auto sun = [] {
            Edges edges;
            Ring(edges, {}, {2.4f, 0, 0}, {0, 2.4f, 0});
            for (int i = 0; i < 8; ++i) {
                const float     a = i * kPi / 4;
                const glm::vec3 axis{std::cos(a), std::sin(a), 0};
                Edge(edges, 4.4f * axis, 5.8f * axis);
            }
            return std::make_shared<Geometry>(std::move(edges));
        }();
        static const auto ticks = [] {
            Edges edges;
            for (const auto axis : {
                     glm::vec3{1, 0, 0},
                     glm::vec3{0, 1, 0}
            }) {
                Edge(edges, -11.5f * axis, -4.75f * axis);
                Edge(edges, 4.75f * axis, 11.5f * axis);
            }
            return std::make_shared<Geometry>(std::move(edges));
        }();
        for (const auto& grip : layout->grips_) {
            if (!grip) {
                continue;
            }
            const bool energy = grip->kind_ == LightGrip::Kind::ENERGY;
            const bool aim    = grip->kind_ == LightGrip::Kind::AIM;
            Detail::DrawLightBadge(
                frame,
                grip->center_,
                energy ? Badge::ENERGY
                : aim  ? Badge::TARGET
                       : Badge::GRIP,
                opacity);
            if (energy || aim) {
                if (aim) {
                    style.width_ = 3.25f;
                    style.color_ = ink;
                    frame.Stroke(ticks, frame.Placement(grip->center_), style, opacity * .85f);
                }
                style.width_ = 1.35f;
                style.color_ = aim ? Color{1, .94f, .8f, 1} : gold;
                frame.Stroke(energy ? sun : ticks, frame.Placement(grip->center_), style, opacity);
            }
        }
    }
    Detail::DrawLightBadge(frame, center, selected_ ? Badge::SELECTED : Badge::SOURCE, opacity);
    auto        placement = frame.Placement(center);
    const auto* icon      = &symbol_;
    if (layout->facing_ == LightLayout::Facing::SIDE) {
        const auto direction = layout->direction_;
        const auto x         = placement[0];
        const auto y         = placement[1];
        placement[0]         = x * direction.y - y * direction.x;
        placement[1]         = x * direction.x + y * direction.y;
    } else {
        static const std::array spot{AxialSymbol(Kind::SPOT, true), AxialSymbol(Kind::SPOT, false)};
        static const std::array area{AxialSymbol(Kind::AREA, true), AxialSymbol(Kind::AREA, false)};
        static const std::array sun{
            AxialSymbol(Kind::DIRECTIONAL, true), AxialSymbol(Kind::DIRECTIONAL, false)};
        const auto& icons = source_.kind_ == Kind::SPOT   ? spot
                            : source_.kind_ == Kind::AREA ? area
                                                          : sun;
        icon              = &icons[layout->facing_ == LightLayout::Facing::AWAY];
    }
    // An opaque graphite disc keeps the symbol crisp over bright PBR highlights.
    placement[0] *= .72f;
    placement[1] *= .72f;
    style.color_ =
        selected_
            ? Color{1, .88f, .65f, 1}
            : Color{.48f + .52f * tint_.r_, .48f + .52f * tint_.g_, .48f + .52f * tint_.b_, 1};
    style.width_ = 1.45f;
    frame.Stroke(*icon, placement, style, opacity);
}
}
