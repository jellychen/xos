/**
 * @file control-paths.cc
 * @brief Generate the same logical paths for GPU triangles and pointer queries.
 */

#include "control-paths.h"
#include "../scene/geometry.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Keep drawing order and hit priority identical, including the shaft/knob overlap.
 */
using Handle = ControlHandle;
using Mode   = Transformer::Mode;
using Point  = glm::vec2;

/**
 * @brief Linear axis, uniform scale, highlight and screen translation tints.
 */
constexpr Color kAxes[] = {
    {0.991f, 0.105f, 0.110f, 1},
    {0.037f, 0.761f, 0.451f, 1},
    {0.017f, 0.332f, 1.000f, 1}
};
constexpr Color kRing     = {0.077f, 0.270f, 0.913f, 0.92f};
constexpr Color kSelected = {1.000f, 0.650f, 0.080f, 1};
constexpr Color kScreen   = {1.000f, 1.000f, 1.000f, 1};

/**
 * @brief Resolve the X, Y or Z member of a contiguous operation family.
 * @param first First handle of the family.
 * @param axis Zero-based axis.
 * @return Corresponding operation.
 */
[[nodiscard]] Handle Axis(Handle first, int axis) noexcept {
    return Handle(int(first) + axis);
}

/**
 * @brief Rotate a unit screen direction by ninety degrees.
 * @param point Input direction.
 * @return Perpendicular of the same length.
 */
[[nodiscard]] Point Perpendicular(Point point) noexcept {
    return {-point.y, point.x};
}

/**
 * @brief Walk short fixed paths without allocating geometry during pointer queries.
 * @details In pick mode each later hit replaces earlier ones, exactly like the
 * painter's order of the depth-independent triangle stream.
 */
class HandlePaths final {
public:

    /**
     * @brief Select geometry generation or allocation-free hit testing.
     * @param shape Camera-relative handle positions and feedback.
     * @param point Optional logical position relative to the pivot.
     */
    explicit HandlePaths(const ControlPaths& shape, std::optional<Point> point = {})
        : shape_(shape), query_(point), fringe_(0.5f / shape.pixel_ratio_) {
    }

    /**
     * @brief Traverse all enabled handles once in back-to-front order.
     * @return Topmost hit when picking, or NONE when building.
     */
    Handle Draw() {
        /*
         * Keep the ring behind the arrowheads. No overlapping hit can steal a
         * translation arrow or an axis-scale knob from the foreground.
         */
        const auto& axes   = shape_.axes_;
        const auto  radius = shape_.radius_;
        if (shape_.segment_) {
            /*
             * Paint the endpoints last. The start wins for a zero-length axis,
             * so a user can separate coincident endpoints without another tool.
             */
            const auto tip  = shape_.tip_;
            const auto size = shape_.radius_;
            const auto tint = shape_.highlight_ == Handle::AXIS_LINE ? kScreen : kAxes[0];
            if (glm::length(tip) > 1e-4f) {
                const auto offset =
                    glm::normalize(tip) * std::min(size * 1.2f, glm::length(tip) / 2);
                Line(Handle::AXIS_LINE, tint, {}, tip, 1);
                Line(
                    Handle::AXIS_LINE,
                    tint,
                    shape_.midpoint_ - offset,
                    shape_.midpoint_ + offset,
                    size * 0.8f,
                    true);
            }
            const bool targetHover = shape_.highlight_ == Handle::AXIS_TARGET;
            const bool startHover  = shape_.highlight_ == Handle::AXIS_START;
            if (shape_.end_visible_) {
                Disc(
                    Handle::AXIS_TARGET,
                    targetHover ? kScreen : kAxes[1],
                    tip,
                    size * (targetHover ? 0.7f : 0.5f));
            }
            if (shape_.start_visible_) {
                Disc(
                    Handle::AXIS_START,
                    startHover ? kScreen : Color{1, 0.745f, 0.133f, 1},
                    {},
                    size * (startHover ? 0.7f : 0.5f));
            }
            return hit_;
        }
        if (shape_.haft_) {
            /*
             * A normal parallel to the eye projects to a point. Keep the ball
             * visible, but never capture an indeterminate axial displacement.
             */
            const auto tip = axes[2] * radius;
            if (query_ && tip == Point{} && !shape_.depth_drag_) {
                return Handle::NONE;
            }
            if (shape_.guide_ && glm::length(tip) > .001f) {
                const auto end = glm::normalize(tip) * radius;
                const Color yellow{1.f, .76f, .075f, 1.f};
                if (shape_.centered_) {
                    const bool held = shape_.active_ == Handle::HAFT;
                    const bool hot = held || shape_.highlight_ == Handle::HAFT;
                    const Color tint = held ? yellow : hot ? kScreen : Color{1.f, .86f, .22f, 1.f};
                    if (hot && !query_) {
                        Line(Handle::NONE, {1.f, .85f, .2f, .58f}, -14.f * end, 14.f * end, .65f);
                    }
                    Line(Handle::HAFT, tint, -end, end, hot ? 2.f : 1.5f);
                    Disc(Handle::HAFT, tint, {}, hot ? 8.5f : 7.f);
                    return hit_;
                }
                if (!query_) {
                    Line(Handle::NONE, {1.f, .76f, .075f, .38f}, -2.5f * end, 3.2f * end, .8f);
                }
                const bool hot = shape_.highlight_ == Handle::HAFT;
                const auto color = hot ? kAxes[0] : yellow;
                Line(Handle::HAFT, color, {}, end, 1.5f);
                // The pivot is a real pick target even when the shaft lies over
                // the highlighted edge. Keep the thin extension passive.
                const float ring = hot ? 8.f : 6.f;
                Arc(Handle::HAFT, kScreen, {ring, 0}, {0, ring}, 0,
                    2 * std::numbers::pi_v<float>, 1.5f);
                Disc(Handle::HAFT, color, end, hot ? 8.5f : 7.f);
                return hit_;
            }
            const auto color = shape_.highlight_ == Handle::HAFT ? kAxes[0] : kAxes[2];
            Line(Handle::HAFT, color, {}, tip, radius * 0.08f);
            Disc(Handle::HAFT, color, tip, radius * 0.20f);
            if (!query_ && shape_.active_ == Handle::HAFT) {
                /*
                 * The red base ring marks the plane normal to the sliding direction.
                 * At grazing angles its projection becomes a straight stroke.
                 */
                const auto a = axes[0] * (radius / 3);
                const auto b = axes[1] * (radius / 3);
                if (std::abs(glm::dot(Perpendicular(a), b)) > 0.1f) {
                    Arc(Handle::NONE, kAxes[0], a, b, 0, 2 * std::numbers::pi_v<float>, 2);
                } else {
                    const auto axis = glm::length(a) > glm::length(b) ? a : b;
                    Line(Handle::NONE, kAxes[0], -axis, axis, 2);
                }
            }
            return hit_;
        }
        const bool translate = shape_.mode_ == Mode::ALL || shape_.mode_ == Mode::TRANSLATE;
        const bool rotate    = shape_.mode_ == Mode::ALL || shape_.mode_ == Mode::ROTATE;
        const bool scale     = shape_.mode_ == Mode::ALL || shape_.mode_ == Mode::SCALE;
        if (scale) {
            const auto ratio = shape_.active_ == Handle::SCALE_ALL ? shape_.stretch_ : 1.0f;
            Arc(Handle::SCALE_ALL,
                kRing,
                {radius * ratio, 0},
                {0, radius * ratio},
                0,
                2 * std::numbers::pi_v<float>,
                1.6f);
        }

        if (rotate) {
            RotationArcs(ControlPaths::kRotationRadius * radius);
        }
        if (translate) {
            for (int i = 0; i < 3; ++i) {
                const auto a = axes[(i + 1) % 3];
                const auto b = axes[(i + 2) % 3];
                if (std::abs(glm::dot(Perpendicular(a), b)) >= .12f) {
                    const float pad    = .078f * radius;
                    auto        center = (a + b) * (.18f * radius);
                    if (shape_.clearance_ > 0) {
                        const float minimum = shape_.clearance_ + pad + 4;
                        if (glm::length(center) < minimum) {
                            center = glm::normalize(center) * minimum;
                        }
                    }
                    TranslationPad(Axis(Handle::MOVE_YZ, i), kAxes[i], center, pad);
                }
            }
        }

        /*
         * Draw the arrows before the scale knobs. Short projected shafts have
         * no stable direction and their knobs would overlap the pivot.
         */
        for (int i = 0; i < 3; ++i) {
            const auto tip    = axes[i] * radius;
            const auto length = glm::length(tip);
            if (!translate || length < 0.15f * radius) {
                continue;
            }
            const auto operation = Axis(Handle::MOVE_X, i);
            const auto direction = tip / length;
            const auto gap       = shape_.clearance_;
            if (gap > 0 && length <= gap + 6) {
                continue;
            }
            const auto head  = std::min(0.14f * radius, (length - gap) * 0.5f);
            const auto base  = tip - direction * head;
            const auto start = gap > 0 ? direction * gap : -0.07f * tip;
            Line(operation, kAxes[i], start, base, 2);
            Line(operation, kAxes[i], base, tip, 0.10f * radius, true);
        }
        if (scale) {
            for (int i = 0; i < 3; ++i) {
                if (glm::length(axes[i]) < 0.15f) {
                    continue;
                }
                const auto operation = Axis(Handle::SCALE_X, i);
                const auto initial   = 0.70f * radius * axes[i];
                const auto current =
                    operation == shape_.active_ ? initial * shape_.stretch_ : initial;
                if (!query_ && operation == shape_.active_) {
                    /*
                     * Bound guide work for very long drags beyond the viewport.
                     */
                    const auto length = glm::distance(initial, current);
                    const auto step   = std::max(7.0f, length / 128);
                    for (float d = 0; d < length; d += step) {
                        const auto a = glm::mix(initial, current, d / length);
                        const auto b = glm::mix(initial, current, std::min(d + 3, length) / length);
                        Line(Handle::NONE, kScreen, a, b, 1.2f);
                    }
                }
                Disc(operation, kAxes[i], current, 0.064f * radius);
            }
        }
        if (translate) {
            TranslationPad(
                Handle::MOVE_SCREEN, kScreen, {0.792f * radius, -0.792f * radius}, 0.08f * radius);
        }
        return hit_;
    }

    /**
     * @brief Transfer immutable triangle, color and coverage streams to the device cache.
     * @return One indexed geometry, or null for an empty path list.
     */
    std::shared_ptr<const Geometry> Build() {
        /*
         * Reserve once for a typical 100-pixel control. No reservation is made
         * by the pointer-only path. Individual paths share adjacent vertices.
         */
        const auto capacity = shape_.segment_ || shape_.haft_ ? 192u : 1024u;
        vertices_.reserve(capacity);
        colors_.reserve(capacity);
        indices_.reserve(capacity * 5);
        Draw();
        if (indices_.empty()) {
            return {};
        }
        return std::make_shared<Geometry>(
            std::move(vertices_),
            std::move(indices_),
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors_));
    }

private:

    /**
     * @brief Distinguish plane constraints from the emitter at a reserved pivot.
     * @param operation Plane or screen translation.
     * @param color Normal-axis tint or white for unconstrained screen movement.
     * @param center Position relative to the Transformer origin in logical pixels.
     * @param radius Original pick radius, preserved for the smaller visual pads.
     */
    void TranslationPad(Handle operation, Color color, Point center, float radius) {
        if (query_ || shape_.clearance_ == 0 || radius < 5) {
            Disc(operation, color, center, radius);
            return;
        }

        // Use a dark inset to keep the constraints legible against bright geometry.
        constexpr Color kInset{.016f, .018f, .023f, 1.f};
        const bool      screen = operation == Handle::MOVE_SCREEN;
        const float     rim    = screen ? radius : .68f * radius;
        Disc(operation, color, center, rim);
        Disc(operation, kInset, center, rim - 1.4f, false);
        if (!screen) {
            Disc(operation, color, center, rim * .33f);
            return;
        }

        // All four tips remain inside the original screen-plane hit circle.
        for (const auto axis : {
                 Point{1, 0},
                 Point{0, 1}
        }) {
            const auto stem = axis * (rim * .36f);
            const auto tip  = axis * (rim * .71f);
            Line(operation, color, center - stem, center + stem, 1.2f);
            Line(operation, color, center + stem, center + tip, rim * .47f, true);
            Line(operation, color, center - stem, center - tip, rim * .47f, true);
        }
    }

    /**
     * @brief Connect the positive local axes and expand only the captured arc.
     * @param radius Logical rotation radius.
     */
    void RotationArcs(float radius) {
        constexpr float kPi = std::numbers::pi_v<float>;
        /*
         * Paint flattened projections first so a shared endpoint still
         * selects the same facing arc as before, on every axis.
         */
        for (const bool flat : {true, false}) {
            for (int i = 0; i < 3; ++i) {
                if (shape_.EdgeOn(i) != flat) {
                    continue;
                }
                const auto& [a, b]   = shape_.rings_[i];
                const auto operation = Axis(Handle::ROTATE_X, i);
                const auto sweep     = operation == shape_.active_ ? 2 * kPi : .5f * kPi;
                Arc(operation, kAxes[i], radius * a, radius * b, 0, sweep, 2);
            }
        }
        if (query_ || shape_.active_ < Handle::ROTATE_X || shape_.active_ > Handle::ROTATE_Z) {
            return;
        }

        /*
         * Keep feedback over every ring, using the original drag projection.
         */
        const int  axis  = int(shape_.active_) - int(Handle::ROTATE_X);
        const auto u     = radius * shape_.rings_[axis][0];
        const auto v     = radius * shape_.rings_[axis][1];
        const auto start = shape_.start_angle_;
        const auto sweep = std::fmod(shape_.sweep_, 2 * kPi);
        const auto from  = u * std::cos(start) + v * std::sin(start);
        const auto to    = u * std::cos(start + sweep) + v * std::sin(start + sweep);
        Line(Handle::NONE, kScreen, {}, from, 1);
        Line(Handle::NONE, kSelected, {}, to, 1.5f);
        Arc(Handle::NONE, kSelected, u, v, start, sweep, 4);
    }

    /**
     * @brief Append a logical vertex carrying straight-alpha edge coverage.
     * @param point Pivot-relative position.
     * @param color Linear tint.
     * @param alpha Fraction of the covered pixel.
     */
    void VertexAt(Point point, Color color, float alpha) {
        color.a_ *= alpha;
        vertices_.push_back(Vertex{
            .position_ = {point.x, point.y, fraction_},
              .normal_ = {      0,       0,         1}
        });
        colors_.push_back(color);
    }

    /**
     * @brief Join two bands of adjacent vertices without overlapping the coverage ramp.
     * @param a First index on the previous cross section.
     * @param b First index on the next cross section.
     */
    void Quad(std::uint32_t a, std::uint32_t b) {
        indices_.insert(indices_.end(), {a, a + 1, b, b, a + 1, b + 1});
    }

    /**
     * @brief Emit one cross section with a one-device-pixel coverage ramp on each side.
     * @param center Position on the path.
     * @param normal Unit direction across the stroke.
     * @param width Full logical stroke width.
     * @param color Straight linear tint.
     * @param join Whether to connect to the preceding cross section.
     */
    void Band(Point center, Point normal, float width, Color color, bool join) {
        /*
         * Interpolate the shaft in projected screen space. All four vertices
         * across a section have the same depth, including its antialias ramp.
         */
        if (shape_.segment_) {
            const auto span = glm::dot(shape_.tip_, shape_.tip_);
            fraction_ = span > 0 ? std::clamp(glm::dot(center, shape_.tip_) / span, 0.f, 1.f) : 0.f;
        }
        const auto index = std::uint32_t(vertices_.size());
        const auto outer = normal * (0.5f * width + fringe_);
        const auto inner = normal * std::max(0.0f, 0.5f * width - fringe_);
        VertexAt(center - outer, color, 0);
        VertexAt(center - inner, color, 1);
        VertexAt(center + inner, color, 1);
        VertexAt(center + outer, color, 0);
        if (join) {
            /*
             * Connect left fringe, solid center and right fringe independently.
             */
            for (unsigned i = 0; i < 3; ++i) {
                Quad(index - 4 + i, index + i);
            }
        }
    }

    /**
     * @brief Test the closest point on one finite segment.
     * @param operation Handle to report.
     * @param a Segment start.
     * @param b Segment end.
     * @param width Logical stroke width before adding pointer tolerance.
     */
    void Test(Handle operation, Point a, Point b, float width) {
        const auto d = b - a;
        const auto t = std::clamp(glm::dot(*query_ - a, d) / glm::dot(d, d), 0.0f, 1.0f);
        if (glm::distance(*query_, a + d * t) <= width * 0.5f + 4.0f) {
            hit_ = operation;
        }
    }

    /**
     * @brief Draw or test a straight shaft, tapered arrowhead or gesture guide.
     * @param operation Associated handle.
     * @param color Linear axis tint.
     * @param a Segment start.
     * @param b Segment end.
     * @param width Logical width at the start.
     * @param tapered Narrow the far end to a point for an arrowhead.
     */
    void Line(Handle operation, Color color, Point a, Point b, float width, bool tapered = false) {
        if (a == b) {
            return;
        }
        if (query_) {
            Test(operation, a, b, width);
            return;
        }
        const auto normal = Perpendicular(glm::normalize(b - a));
        const auto tint =
            shape_.highlight_ == operation && !shape_.segment_ && !shape_.haft_ ? kSelected : color;
        Band(a, normal, width, tint, false);
        Band(b, normal, tapered ? 0 : width, tint, true);
    }

    /**
     * @brief Tessellate a projected ellipse with analytic tangent normals.
     * @param operation Local rotation or uniform scale.
     * @param color Base tint.
     * @param u Projected cosine radius.
     * @param v Projected sine radius.
     * @param start Initial parameter in radians.
     * @param sweep Signed length in radians.
     * @param width Logical stroke width.
     */
    void
    Arc(Handle operation, Color color, Point u, Point v, float start, float sweep, float width) {
        if (std::abs(sweep) < 1e-5f) {
            return;
        }

        /*
         * Bound chord error as the logical size grows. Step by a rotation recurrence
         * instead of evaluating trigonometric functions at every vertex or pick.
         */
        const auto extent = std::max(glm::length(u), glm::length(v));
        /*
         * At a subpixel minor radius the tangent can vanish or reverse within
         * one step. Stroke the same chords individually to avoid inverted
         * coverage bands or a zero normal at a projected turning point.
         */
        const bool flat = std::abs(glm::dot(Perpendicular(u), v)) <= extent * fringe_;
        const auto count =
            int(std::clamp(std::ceil(std::abs(sweep) * std::sqrt(extent)), 4.f, 256.f));
        const auto step  = sweep / count;
        const auto delta = Point{std::cos(step), std::sin(step)};
        const auto tint =
            shape_.highlight_ == operation && !shape_.segment_ && !shape_.haft_ ? kSelected : color;
        auto phase = Point{std::cos(start), std::sin(start)};
        auto last  = u * phase.x + v * phase.y;
        for (int i = 0; i <= count; ++i) {
            const auto point = u * phase.x + v * phase.y;
            if (query_ || flat) {
                if (i > 0) {
                    Line(operation, color, last, point, width);
                }
            } else {
                const auto normal = Perpendicular(glm::normalize(v * phase.x - u * phase.y));
                Band(point, normal, width, tint, i > 0);
            }
            last  = point;
            phase = phase * delta.x + Perpendicular(phase) * delta.y;
        }
    }

    /**
     * @brief Draw or pick one camera-facing circular handle.
     * @param operation Operation selected by this pad.
     * @param color Linear tint.
     * @param center Logical pad center.
     * @param radius Logical radius.
     * @param highlight Recolor the face on hover, except for the inset of a composite pad.
     */
    void Disc(Handle operation, Color color, Point center, float radius, bool highlight = true) {
        if (query_) {
            if (glm::distance(*query_, center) <= radius + 2.5f) {
                hit_ = operation;
            }
            return;
        }

        /*
         * A solid fan and a separate outer fringe avoid double coverage in the
         * middle and keep very small knobs legible without a private MSAA target.
         */
        const auto tint =
            highlight && shape_.highlight_ == operation && !shape_.segment_ && !shape_.haft_
                ? kSelected
                : color;

        /*
         * A directed endpoint owns its entire disk at the depth used for ray hits.
         */
        fraction_         = operation == Handle::AXIS_TARGET ? 1.f : 0.f;
        const auto origin = std::uint32_t(vertices_.size());
        const auto count  = int(std::clamp(std::ceil(7.0f * std::sqrt(radius)), 12.f, 96.f));
        const auto step   = 2 * std::numbers::pi_v<float> / count;
        const auto delta  = Point{std::cos(step), std::sin(step)};
        auto       normal = Point{1, 0};
        VertexAt(center, tint, 1);
        for (int i = 0; i <= count; ++i) {
            const auto index = std::uint32_t(vertices_.size());
            VertexAt(center + normal * std::max(radius - fringe_, 0.0f), tint, 1);
            VertexAt(center + normal * (radius + fringe_), tint, 0);
            if (i > 0) {
                indices_.insert(indices_.end(), {origin, index - 2, index});
                Quad(index - 2, index);
            }
            normal = normal * delta.x + Perpendicular(normal) * delta.y;
        }
    }

    /**
     * @brief Borrowed paths, optional query point, coverage half-width and last hit.
     */
    const ControlPaths&  shape_;
    std::optional<Point> query_;
    float                fringe_;
    Handle               hit_{};
    /**
     * @brief Directed segment interpolation coordinate, zero for pivot-plane handles.
     */
    float fraction_{};

    /**
     * @brief GPU-bound streams, left empty throughout pointer queries.
     */
    std::vector<Vertex>        vertices_;
    std::vector<Color>         colors_;
    std::vector<std::uint32_t> indices_;
};

}

/**
 * @brief Compare projected height to the one-point half stroke plus pointer slop.
 * @param axis Local rotation axis.
 * @return True when a plane inverse would amplify sub-tolerance motion.
 */
bool ControlPaths::EdgeOn(int axis) const noexcept {
    const auto& [a, b] = rings_[axis];
    const auto area    = std::abs(glm::dot(Perpendicular(a), b));
    return radius_ * kRotationRadius * area <= 5.f * std::max(glm::length(a), glm::length(b));
}

/**
 * @brief Intersect logical paths in painter order without creating any draw data.
 * @param point Pointer relative to the pivot.
 * @return Foremost operation or NONE on a miss.
 */
ControlHandle ControlPaths::Pick(glm::vec2 point) const {
    if (clearance_ > 0 && glm::length(point) <= clearance_) {
        return Handle::NONE;
    }
    return HandlePaths{*this, point}.Draw();
}

/**
 * @brief Publish the same paths as a single indexed triangle packet.
 * @return Shareable immutable mesh or null for no visible handles.
 */
std::shared_ptr<const Geometry> ControlPaths::Build() const {
    return HandlePaths{*this}.Build();
}

}
