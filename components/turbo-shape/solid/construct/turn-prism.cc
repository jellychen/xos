/**
 * @file turn-prism.cc
 * @brief Cuts the section at radial extrema before turning its leading boundary.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "motion-envelope.h"
#include "extrude.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Turning frame in the sketch plane, shared by the exterior and each hole.
 */
struct Orbit {
    /**
     * @brief Axis intersection, positive sketch normal and signed motion.
     */
    Point  centre_, normal_;
    double angle_;

    /**
     * @brief Moves a radius through the total angle.
     * @param r Radius in the sketch plane.
     * @return Final radius.
     */
    Point End(Point r) const {
        return std::cos(angle_) * r + std::sin(angle_) * glm::cross(normal_, r);
    }

    /**
     * @brief Replaces an outward radial minimum by the exposed portions of its two endpoint traces.
     * @param a First end of the chord.
     * @param b Second end at the same radius.
     * @param out Spatial contour under construction.
     * @return False if the turn would wrap around the axis.
     */
    bool Bridge(Point a, Point b, std::vector<Curve>& out) const {
        const auto width  = std::atan2(glm::dot(normal_, glm::cross(a, b)), glm::dot(a, b));
        const auto travel = std::abs(angle_);
        const auto start  = angle_ > 0. ? a : End(a);
        if (!(width > 0. && width + travel < 2. * std::numbers::pi)) {
            return false;
        }
        /*
         * Once the two endpoint arcs overlap the chord is buried. Before
         * contact the two exposed chord segments meet on the bisecting ray.
         */
        if (travel >= width) {
            auto arc = Curve::Arc(centre_, start, normal_, width + travel);
            if (!arc) {
                return false;
            }
            out.push_back(std::move(*arc));
            return true;
        }
        const auto mid   = .5 * (a + b);
        const auto meet  = centre_ + mid + std::tan(.5 * angle_) * glm::cross(normal_, mid);
        auto       first = Curve::Arc(centre_, start, normal_, travel);
        auto       left  = Curve::LineChecked(centre_ + (angle_ > 0. ? End(a) : a), meet);
        auto       right = Curve::LineChecked(meet, centre_ + (angle_ > 0. ? b : End(b)));
        auto       last  = Curve::Arc(centre_, angle_ > 0. ? b : End(b), normal_, travel);
        if (!first || !left || !right || !last) {
            return false;
        }
        out.push_back(std::move(*first));
        out.push_back(std::move(*left));
        out.push_back(std::move(*right));
        out.push_back(std::move(*last));
        return true;
    }

    /**
     * @brief Appends the envelope of one material-left contour.
     * @param frame Placement of the sketch.
     * @param loop Directed polygon.
     * @param out Connected spatial curves.
     * @return False on a stationary characteristic or an invalid edge.
     */
    bool Append(const PlaneForm& frame, std::span<const glm::dvec2> loop, std::vector<Curve>& out)
        const {
        std::vector<Point> radii;
        radii.reserve(2 * loop.size());
        const auto radial = [&](glm::dvec2 p) {
            return (frame.origin_ - centre_) + p.x * frame.du_ + p.y * frame.dv_;
        };
        /*
         * The outward velocity changes sign at the perpendicular foot
         * from the axis to each edge. Split there before moving a segment.
         */
        for (unsigned i = 0; i < loop.size(); ++i) {
            const auto a = radial(loop[i]), b = radial(loop[(i + 1) % loop.size()]);
            const auto d = b - a;
            const auto t = -glm::dot(a, d) / glm::dot(d, d);
            radii.push_back(a);
            if (t > 1.e-13 && t < 1. - 1.e-13) {
                radii.push_back(a + t * d);
            }
        }
        /*
         * Start at the smallest radius so both ends of any outward
         * chord lie together in the ordered sequence.
         */
        const auto nearest =
            std::ranges::min_element(radii, {}, [](Point r) { return glm::dot(r, r); });
        std::rotate(radii.begin(), nearest, radii.end());
        const auto front  = [&](Point a, Point b) { return angle_ * glm::dot(a + b, b - a) < 0.; };
        bool       moving = front(radii.back(), radii.front());
        for (unsigned i = 0; i < radii.size(); ++i) {
            const auto a = radii[i], b = radii[(i + 1) % radii.size()];
            const auto next = front(a, b);
            if (!(glm::length(a) > 1.e-13 * glm::length(b - a))) {
                return false;
            }
            if (i > 0 && i + 2 < radii.size() && moving == (angle_ < 0.)) {
                const auto c     = radii[i + 2];
                const auto scale = glm::length(a);
                if (glm::length(b - .5 * (a + c)) < 1.e-13 * scale &&
                    std::abs(glm::length(c) - scale) < 1.e-13 * scale &&
                    glm::dot(normal_, glm::cross(a, c)) > 0. &&
                    front(c, radii[(i + 3) % radii.size()]) != moving) {
                    if (!Bridge(a, c, out)) {
                        return false;
                    }
                    moving = !moving;
                    ++i;
                    continue;
                }
            }
            if (moving != next) {
                auto arc =
                    Curve::Arc(centre_, moving ? End(a) : a, normal_, moving ? -angle_ : angle_);
                if (!arc) {
                    return false;
                }
                out.push_back(std::move(*arc));
                moving = next;
            }
            auto line = Curve::LineChecked(
                centre_ + (moving ? End(a) : a), centre_ + (moving ? End(b) : b));
            if (!line) {
                return false;
            }
            out.push_back(std::move(*line));
        }
        return true;
    }
};
}

/**
 * @brief Turns the complete sketch and restores the original signed depth.
 * @param body Perpendicular extrusion.
 * @param axis Normalized axis.
 * @param angle Positive radians.
 * @return A closed tool envelope or failure.
 */
Body TurnPrism(const Body& body, const RotationAxis& axis, double angle) {
    if (!body.IsExtrusion()) {
        return {};
    }
    const auto  region = body.Profile();
    const auto& f      = region.frame_;
    const auto  n      = glm::cross(f.du_, f.dv_);
    if (glm::length(glm::cross(n, axis.direction_)) > 1.e-14) {
        return {};
    }
    const auto         centre = axis.origin_ + n * glm::dot(f.origin_ - axis.origin_, n);
    const Orbit        turn{centre, n, std::copysign(angle, glm::dot(n, axis.direction_))};
    std::vector<Curve> edges;
    if (!turn.Append(f, region.outer_, edges)) {
        return {};
    }
    for (const auto& hole : region.holes_) {
        if (!turn.Append(f, hole, edges)) {
            return {};
        }
    }
    auto result = Extrude(edges, n * body.Height());
    /*
     * A narrow annular sector can have intersecting endpoint chords even
     * when the two exact orbits are disjoint. Subdivide the rational arcs
     * without changing their loci, then validate the entire shell again.
     */
    for (unsigned pass = 0; !result && pass < 3; ++pass) {
        std::vector<Curve> refined;
        refined.reserve(2 * edges.size());
        for (const auto& edge : edges) {
            if (edge.Controls().size() == 2) {
                refined.push_back(edge);
                continue;
            }
            const auto spans = edge.BezierPieces();
            if (spans.empty() || refined.size() + 2 * spans.size() > 4096) {
                return {};
            }
            for (const auto& span : spans) {
                const auto range  = span.Space().Range();
                auto       halves = span.Split(std::midpoint(range.x, range.y));
                if (!halves) {
                    return {};
                }
                refined.push_back(std::move(halves->first));
                refined.push_back(std::move(halves->second));
            }
        }
        edges  = std::move(refined);
        result = Extrude(edges, n * body.Height());
    }
    return result && result.Volume() > body.Volume() ? result : Body{};
}
}
