/**
 * @file sweep.cc
 * @brief Transports positive rational section curves along exact sweep segments.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "sweep.h"
#include "extrude.h"
#include "loft.h"
#include "loft-section.h"
#include "patch.h"
#include "revolve.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid {
namespace {
using Point                        = glm::dvec3;
using Control                      = glm::dvec4;
constexpr std::size_t kMaxControls = 1u << 20;

/**
 * @brief Reads a positive homogeneous control in model coordinates.
 * @param p Projective control.
 * @return Cartesian point.
 */
Point Cartesian(Control p) {
    return Point(p) / p.w;
}

/**
 * @brief Checks the finite clamped representation before forming tensor products.
 * @param curve Bounded profile or path.
 * @return True if convex hull bounds apply to the whole curve.
 */
bool Positive(const Curve& curve) {
    const auto row = curve.Controls();
    return row.size() >= 2 && row.size() <= 4096 && curve.Space().IsClamped() &&
           std::ranges::all_of(row, [](auto p) { return p.w > 0.; });
}

/**
 * @brief A rigid station transition with no spin along its tangent.
 */
struct Motion {
    /**
     * @brief Translation along a line or center of a turn in world space.
     */
    Point offset_{};

    /**
     * @brief Directed unit axis and positive angle of a turn, zero angle for a line.
     */
    Point  axis_{};
    double angle_ = 0.;

    /**
     * @brief Rotates a vector about the directed arc axis.
     * @param v Input displacement.
     * @param angle Signed angle in radians.
     * @return Transported displacement.
     */
    [[nodiscard]] Point Rotate(Point v, double angle) const {
        const double c = std::cos(angle);
        return c * v + std::sin(angle) * glm::cross(axis_, v) +
               (1. - c) * glm::dot(axis_, v) * axis_;
    }

    /**
     * @brief Carries a point to the next station.
     * @param p Initial position.
     * @return Transformed point.
     */
    [[nodiscard]] Point Apply(Point p) const {
        return angle_ == 0. ? p + offset_ : offset_ + Rotate(p - offset_, angle_);
    }
};

/**
 * @brief Identifies a line or an exact circle without replacing a general spline by samples.
 * @param piece Clamped path curve.
 * @param motion Receives the positive turn or line translation.
 * @return True for a supported nonzero displacement.
 */
bool Decode(const Curve& piece, Motion& motion) {
    const auto row = piece.Controls();
    if (row.size() == 2) {
        motion.offset_ = Cartesian(row.back()) - Cartesian(row.front());
        return glm::length(motion.offset_) > 0.;
    }
    PlaneForm plane;
    if (!(Detail::CircularFrame(piece, plane) > 0.)) {
        return false;
    }
    motion.offset_ = plane.origin_;
    motion.axis_   = glm::cross(plane.du_, plane.dv_);
    const auto end = Cartesian(row.back()) - plane.origin_;
    motion.angle_  = std::atan2(glm::dot(end, plane.dv_), glm::dot(end, plane.du_));
    if (piece.IsClosed()) {
        motion.angle_ = 2. * std::numbers::pi;
    } else if (motion.angle_ < 0.) {
        motion.angle_ += 2. * std::numbers::pi;
    }
    return motion.angle_ > 0.;
}

/**
 * @brief Creates one exact rational turn and checks the section stays outside its bend axis.
 * @param edge Directed section span.
 * @param motion Circular path segment.
 * @param start Path point at the start of this span.
 * @return Tensor patch or failure near the center of curvature.
 */
Surface Turn(const Curve& edge, const Motion& motion, Point start) {
    const auto radial = glm::normalize(start - motion.offset_);
    const auto half = .5 * motion.angle_, w = std::cos(half);
    if (!(w > 1.e-8)) {
        return {};
    }
    const auto row = edge.Controls();
    Tensor     net{
            {edge.Space(), *Basis::Uniform(2)},
            {}
    };
    net.controls_.resize(3 * row.size());
    for (std::size_t i = 0; i < row.size(); ++i) {
        const auto p = Cartesian(row[i]), delta = p - motion.offset_;
        if (!(glm::dot(delta, radial) > 1.e-11 * glm::length(delta))) {
            return {};
        }
        const auto center = motion.offset_ + glm::dot(motion.axis_, delta) * motion.axis_;
        const auto weight = row[i].w;
        net.controls_[i]  = row[i];
        net.controls_[i + row.size()] =
            Control(weight * (w * center + motion.Rotate(p - center, half)), weight * w);
        net.controls_[i + 2 * row.size()] = Control(weight * motion.Apply(p), weight);
    }
    return Surface::Nurbs(std::move(net));
}

}

/**
 * @brief Adds a planar end with one loop per section ring.
 * @param cap Destination face.
 * @param frame Transported plane.
 * @param offsets Ring boundaries.
 * @param first Index of the first station vertex.
 * @param reverse Reverse every ring of the initial cap.
 */
void Detail::EndFace(
    TrimmedFace&              cap,
    const PlaneForm&          frame,
    std::span<const unsigned> offsets,
    unsigned                  first,
    bool                      reverse) {
    cap.surface_  = Surface::Plane(frame);
    cap.reversed_ = reverse;
    for (unsigned l = 1; l < offsets.size(); ++l) {
        auto& ring = l == 1 ? cap.outer_ : cap.holes_.emplace_back();
        for (auto i = offsets[l - 1]; i < offsets[l]; ++i) {
            ring.push_back(first + i);
        }
        if (reverse) {
            std::reverse(ring.begin(), ring.end());
        }
    }
}

/**
 * @brief Assembles wall charts directly on shared station vertices and edges.
 * @param section Owned normalized loops, updated after each accepted segment.
 * @param pieces Ordered path spans with clamped endpoints.
 * @param follow Rotate each section when the tangent turns.
 * @param closed Reuse the initial station instead of creating coincident end caps.
 * @param maps Absolute placements at line ends when constructing mitred joints.
 * @return Independently validated candidate with paired edges throughout.
 */
Body Detail::Carry(
    Detail::LoftSection&        section,
    std::span<const Curve>      pieces,
    bool                        follow,
    bool                        closed,
    std::span<const glm::dmat4> maps) {
    if (!maps.empty() && maps.size() != pieces.size() + 1) {
        return {};
    }
    const auto           initialCurves = maps.empty() ? std::vector<Curve>{} : section.curves_;
    std::vector<Control> mapped;
    auto&                curves = section.curves_;
    const auto           n      = unsigned(curves.size());
    const auto&          cap    = section.cap_;
    if (!n || pieces.size() > 65536 / n || (closed && pieces.size() < 3)) {
        return {};
    }
    auto                     frame = cap.frame_;
    std::vector<TrimmedFace> faces;
    std::vector<CurveEdge>   edges;
    std::vector<Point>       points;
    faces.reserve(n * pieces.size() + 2);
    points.reserve(n * (pieces.size() + 1));
    if (!closed) {
        Detail::EndFace(faces.emplace_back(), frame, cap.offsets_, 0, true);
    }
    for (const auto& edge : curves) {
        points.push_back(Cartesian(edge.Controls().front()));
    }

    std::size_t available = kMaxControls;
    for (unsigned k = 0; k < pieces.size(); ++k) {
        const auto& piece = pieces[k];
        const auto  start = Cartesian(piece.Controls().front());
        Motion      motion;
        if (follow) {
            if (!Decode(piece, motion)) {
                return {};
            }
        } else {
            motion.offset_ = Cartesian(piece.Controls().back()) - start;
        }
        const auto lower = k * n, upper = closed && k + 1 == pieces.size() ? 0u : lower + n;
        for (unsigned i = 0; i < n; ++i) {
            const auto j    = cap.next_[i];
            const auto cost = curves[i].Controls().size() * piece.Controls().size();
            if (cost > available) {
                return {};
            }
            available -= cost;
            auto& face  = faces.emplace_back();
            face.outer_ = {lower + i, lower + j, upper + j, upper + i};
            if (!maps.empty() && piece.Controls().size() == 2) {
                const auto& initial = initialCurves[i];
                mapped.clear();
                for (const auto p : initial.Controls()) {
                    mapped.push_back(maps[k + 1] * p);
                }
                const auto joint = Curve::Create(initial.Space(), mapped);
                if (!joint) {
                    return {};
                }
                face.surface_ = Ruled(curves[i], *joint);
            } else {
                face.surface_ = motion.angle_ > 0. ? Turn(curves[i], motion, start)
                                                   : SweepSurface(curves[i], piece);
            }
            if (!face.surface_) {
                return {};
            }
            const auto& domain = face.surface_.Domain().range_;
            auto        next   = face.surface_.IsoCurveChecked(1, domain[1]->y);
            if (!next) {
                return {};
            }
            if (piece.Controls().size() > 2) {
                auto along = face.surface_.IsoCurveChecked(0, domain[0]->x);
                if (!along) {
                    return {};
                }
                edges.push_back({
                    {lower + i, upper + i},
                    std::move(*along)
                });
            }
            if (curves[i].Controls().size() > 2) {
                edges.push_back({
                    {lower + i, lower + j},
                    std::move(curves[i])
                });
            }
            curves[i] = std::move(*next);
            if (upper) {
                points.push_back(Cartesian(curves[i].Controls().front()));
            }
        }
        if (!maps.empty() && piece.Controls().size() == 2) {
            const auto& m = maps[k + 1];
            frame.origin_ = Point(m * Control(cap.frame_.origin_, 1.));
            frame.du_     = glm::normalize(glm::dmat3(m) * cap.frame_.du_);
            const auto v  = glm::dmat3(m) * cap.frame_.dv_;
            frame.dv_     = glm::normalize(v - glm::dot(v, frame.du_) * frame.du_);
            continue;
        }
        frame.origin_ = motion.Apply(frame.origin_);
        frame.du_     = motion.Rotate(frame.du_, motion.angle_);
        frame.dv_     = motion.Rotate(frame.dv_, motion.angle_);
    }
    if (closed) {
        /*
         * A closed space path may return with residual rotation around
         * its tangent. Never force such a seam shut by matching endpoints.
         */
        const auto& initial = cap.frame_;
        if (!(glm::distance(initial.origin_, frame.origin_) <=
                  1.e-10 * cap.perimeter_ + cap.epsilon_ &&
              glm::distance(initial.du_, frame.du_) <= 1.e-10 &&
              glm::distance(initial.dv_, frame.dv_) <= 1.e-10)) {
            return {};
        }
    } else {
        const auto first = unsigned(pieces.size()) * n;
        Detail::EndFace(faces.emplace_back(), frame, cap.offsets_, first, false);
        for (unsigned i = 0; i < n; ++i) {
            if (curves[i].Controls().size() > 2) {
                edges.push_back({
                    {first + i, first + cap.next_[i]},
                    std::move(curves[i])
                });
            }
        }
    }
    return Body::FromPatches(points, faces, edges);
}

/**
 * @brief Forms the homogeneous product of a profile and the path displacement.
 * @param profile First station in world coordinates.
 * @param path Translational trajectory.
 * @return Untrimmed tensor patch or an empty surface on invalid data.
 */
Surface SweepSurface(const Curve& profile, const Curve& path) {
    if (!Positive(profile) || !Positive(path) ||
        profile.Controls().size() > kMaxControls / path.Controls().size()) {
        return {};
    }
    const auto origin = Cartesian(path.Controls().front());
    Tensor     net{
            {profile.Space(), path.Space()},
            {}
    };
    net.controls_.reserve(profile.Controls().size() * path.Controls().size());
    for (const auto q : path.Controls()) {
        const auto move = Point(q) - q.w * origin;
        for (const auto p : profile.Controls()) {
            net.controls_.emplace_back(q.w * Point(p) + p.w * move, p.w * q.w);
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Validates the path and dispatches exact straight or circular sweeps when possible.
 * @param profile Ordered loops at the path origin.
 * @param path Spatial line, circle or translation pieces.
 * @param frame Rotation-minimizing transport or fixed orientation.
 * @return Validated connected solid or failure.
 */
Body Sweep(std::span<const Curve> profile, std::span<const Curve> path, SweepFrame frame) {
    if (path.empty() || path.size() > 4096 || profile.empty() ||
        (frame != SweepFrame::FOLLOW && frame != SweepFrame::TRANSLATE)) {
        return {};
    }
    if (profile.size() > 4096 || !std::ranges::all_of(profile, Positive)) {
        return {};
    }
    const auto         follow = frame == SweepFrame::FOLLOW;
    std::vector<Curve> pieces;
    for (const auto& curve : path) {
        if (!Positive(curve)) {
            return {};
        }
        if (path.size() == 1) {
            Motion motion;
            if (Decode(curve, motion)) {
                if (!motion.angle_) {
                    return Extrude(profile, motion.offset_);
                }
                if (follow) {
                    const auto radial =
                        glm::normalize(Cartesian(curve.Controls().front()) - motion.offset_);
                    for (const auto& edge : profile) {
                        for (const auto p : edge.Controls()) {
                            const auto delta = Cartesian(p) - motion.offset_;
                            if (!(glm::dot(radial, delta) > 1.e-11 * glm::length(delta))) {
                                return {};
                            }
                        }
                    }
                    return Revolve(
                        profile, RotationAxis{motion.offset_, motion.axis_}, motion.angle_);
                }
            }
        }
        auto spans = curve.BezierPieces();
        if (spans.empty() || pieces.size() + spans.size() > 4096) {
            return {};
        }
        for (auto& span : spans) {
            pieces.push_back(std::move(span));
        }
    }
    const auto tangent = [](const Curve& c, bool end) {
        const auto row = c.Controls();
        const auto k   = end ? row.size() - 2 : 0;
        return glm::normalize(Cartesian(row[k + 1]) - Cartesian(row[k]));
    };
    const auto first    = Cartesian(pieces.front().Controls().front());
    auto       previous = first;
    Point      direction{};
    for (unsigned i = 0; i < pieces.size(); ++i) {
        const auto& piece = pieces[i];
        const auto  start = Cartesian(piece.Controls().front()),
                   end    = Cartesian(piece.Controls().back());
        const auto tol    = 1.e-11 * glm::distance(start, end) + 1.e-14 * glm::length(start);
        if (!(glm::distance(start, previous) <= tol && glm::distance(start, end) > tol) ||
            (follow && i && !(glm::distance(direction, tangent(piece, false)) <= 1.e-9))) {
            return {};
        }
        previous  = end;
        direction = tangent(piece, true);
    }
    const auto closed  = glm::distance(previous, first) <= 1.e-11 * (1. + glm::length(first));
    const auto initial = tangent(pieces.front(), false);
    if (closed && follow && !(glm::distance(initial, direction) <= 1.e-9)) {
        return {};
    }
    Detail::LoftSection base;
    if (!Detail::PrepareLoft(profile, initial, nullptr, base)) {
        return {};
    }
    return Detail::Carry(base, pieces, follow, closed);
}

/**
 * @brief Converts a validated sketch and applies the same spatial sweep path.
 * @param profile Oriented polygonal region with optional holes.
 * @param path Connected curves in model space.
 * @param frame Transport rule.
 * @return Validated body or failure.
 */
Body Sweep(const Region& profile, std::span<const Curve> path, SweepFrame frame) {
    std::vector<Curve> lines;
    return Detail::SketchLines(profile, lines) ? Sweep(lines, path, frame) : Body{};
}

/**
 * @brief Multiplies each homogeneous control by its station's affine placement.
 * @param profile Original section loops, borrowed throughout the call.
 * @param stations World transforms in column-major order.
 * @return Interpolated capped body or failure for singular or projective maps.
 */
Body SweepStations(std::span<const Curve> profile, std::span<const glm::dmat4> stations) {
    if (profile.empty() || stations.size() < 2 || stations.size() > 4096 ||
        profile.size() > 400000 / stations.size()) {
        return {};
    }
    std::size_t count = 0;
    for (const auto& curve : profile) {
        count += curve.Controls().size();
        if (!Positive(curve) || count > kMaxControls / stations.size()) {
            return {};
        }
    }
    std::vector<std::vector<Curve>> sections;
    sections.reserve(stations.size());
    std::vector<Control> controls;
    for (const auto& m : stations) {
        if (m[0].w != 0. || m[1].w != 0. || m[2].w != 0. || m[3].w != 1.) {
            return {};
        }
        const glm::dmat3 linear(m);
        const auto       rows  = glm::transpose(linear);
        const auto       scale = glm::length(rows[0]) * glm::length(rows[1]) * glm::length(rows[2]);
        if (!(std::abs(glm::determinant(linear)) > scale * 1.e-9 && glm::length(rows[0]) < 1.e6 &&
              glm::length(rows[1]) < 1.e6 && glm::length(rows[2]) < 1.e6)) {
            return {};
        }
        auto& section = sections.emplace_back();
        section.reserve(profile.size());
        for (const auto& curve : profile) {
            controls.clear();
            for (const auto p : curve.Controls()) {
                controls.push_back(m * p);
            }
            auto image = Curve::Create(curve.Space(), controls);
            if (!image) {
                return {};
            }
            section.push_back(std::move(*image));
        }
    }
    return Loft(sections);
}

}
