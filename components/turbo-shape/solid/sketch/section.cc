/**
 * @file section.cc
 * @brief Classifies section corners and bounds extensions through rectangular and round bars.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Parallel cutoff for slab slopes and squared radial speeds.
 */
constexpr double kParallel = 1.e-9;

/**
 * @brief Normalizes a bar axis or ray without admitting collapsed vectors.
 * @param axis Direction in world space.
 * @return Unit direction or no value below the kernel resolution.
 */
std::optional<Point> Direction(Point axis) noexcept {
    const double squared = glm::dot(axis, axis);
    if (!(squared >= 1.e-24 && std::isfinite(squared))) {
        return {};
    }
    return axis / std::sqrt(squared);
}

/**
 * @brief Computes signed twice area contributed by the chord of a sketch segment.
 * @param segment Directed piece of the outline.
 * @return Signed moment about the sketch origin.
 */
double ChordMoment(const SketchSegment& segment) noexcept {
    const auto moment = [](UV a, UV b) { return a.x * b.y - a.y * b.x; };
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        return moment(line->front(), line->back());
    }
    if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        const auto point = [&](double t) {
            return arc->center_ + arc->radius_ * UV(std::cos(t), std::sin(t));
        };
        return moment(point(arc->start_), point(arc->start_ + arc->sweep_));
    }
    if (const auto* curve = std::get_if<PlanarCubic>(&segment)) {
        return moment(curve->front(), curve->back());
    }
    if (const auto* conic = std::get_if<ConicSegment>(&segment)) {
        return moment(conic->start_, conic->end_);
    }
    const auto points = std::get<std::span<const UV>>(segment);
    return points.empty() ? std::numeric_limits<double>::quiet_NaN()
                          : moment(points.front(), points.back());
}

/**
 * @brief Sums directed chord moments to match the winding used by section tools.
 * @param outline Cyclic list of sketch segments.
 * @return Signed twice area of the chord polygon.
 */
double Winding(std::span<const SketchSegment> outline) noexcept {
    double result = 0.;
    for (const auto& segment : outline) {
        result += ChordMoment(segment);
    }
    return result;
}

/**
 * @brief Tests the signed turn of an arc against the chord winding.
 * @param segment Sketch segment to classify.
 * @param winding Signed area measure.
 * @return True for a reentrant arc.
 */
bool Inward(const SketchSegment& segment, double winding) noexcept {
    const auto* arc = std::get_if<CircularArc>(&segment);
    return arc && arc->sweep_ * std::copysign(1., arc->radius_) * winding < 0.;
}

/**
 * @brief Checks all borrowed rectangle vertices before computing a reach.
 * @param sections Ordered rectangles.
 * @return True if every vertex is finite.
 */
bool ValidSections(std::span<const SectionBox> sections) noexcept {
    for (const auto& box : sections) {
        for (auto p : box) {
            if (!Detail::Finite(p)) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Marks arcs that turn against the winding of the section.
 * @param outline Cyclic borrowed pieces and their controls.
 * @return One inward flag per piece.
 */
std::vector<bool> InsideCornerArcs(std::span<const SketchSegment> outline) {
    const double      winding = Winding(outline);
    std::vector<bool> flags;
    flags.reserve(outline.size());
    for (const auto& segment : outline) {
        flags.push_back(Inward(segment, winding));
    }
    return flags;
}

/**
 * @brief Detects an open structural section from its inward turns.
 * @param outline Cyclic borrowed pieces and their controls.
 * @return True for a reentrant fillet or adjacent straight segments turning inward.
 */
bool IsOpenSection(std::span<const SketchSegment> outline) noexcept {
    if (outline.empty()) {
        return false;
    }
    const double winding = Winding(outline);
    const auto*  last    = std::get_if<PlanarLine>(&outline.back());
    for (const auto& segment : outline) {
        if (Inward(segment, winding)) {
            return true;
        }
        const auto* line = std::get_if<PlanarLine>(&segment);
        if (last && line) {
            const UV v = last->back() - last->front(), w = line->back() - line->front();
            if ((v.x * w.y - v.y * w.x) * winding < -1.e-9) {
                return true;
            }
        }
        last = line;
    }
    return false;
}

/**
 * @brief Measures the farthest exit of a section through a rectangular bar.
 * @param end Reference end of the member.
 * @param toward Direction of extension.
 * @param sections Borrowed section rectangles at the end.
 * @param box Ordered corners of the bar cross section.
 * @return Signed reach or no value for invalid or parallel geometry.
 */
std::optional<double> ReachThroughBox(
    glm::dvec3                  end,
    glm::dvec3                  toward,
    std::span<const SectionBox> sections,
    const SectionBox&           box) noexcept {
    const auto t = Direction(toward);
    if (!t || !Detail::Finite(end) || !ValidSections(sections) ||
        !ValidSections(std::span(&box, 1))) {
        return {};
    }

    /*
     * Each slab provides one affine exit distance. Cache the active planes
     * once for all rectangles. A parallel slab contributes no finite exit.
     */
    std::array<Point, 2>  normals, faces;
    std::array<double, 2> rates;
    unsigned              count = 0;
    for (unsigned i : {1u, 3u}) {
        const auto n = Direction(box[i] - box[0]);
        if (!n) {
            return {};
        }
        const auto rate = glm::dot(*t, *n);
        if (std::abs(rate) > kParallel) {
            normals[count] = *n;
            faces[count]   = rate > 0. ? box[i] : box[0];
            rates[count++] = rate;
        }
    }
    if (!count) {
        return {};
    }
    const auto exits = [&](Point p) {
        const double a = glm::dot(faces[0] - p, normals[0]) / rates[0];
        return UV(a, count == 1 ? a : glm::dot(faces[1] - p, normals[1]) / rates[1]);
    };
    const auto first = exits(end);
    double     reach = std::min(first.x, first.y);
    for (const auto& rect : sections) {
        Point p    = rect.back();
        auto  left = exits(p);
        for (auto q : rect) {
            const auto right = exits(q);
            reach            = std::max(reach, std::min(right.x, right.y));

            /*
             * The minimum of the two affine exits can peak between corners
             * only at the point where the active slab changes.
             */
            const double slope = (right.x - left.x) - (right.y - left.y);
            if (slope != 0.) {
                const double u = (left.y - left.x) / slope;
                if (u > 0. && u < 1.) {
                    const auto mid = exits(p + (q - p) * u);
                    reach          = std::max(reach, std::min(mid.x, mid.y));
                }
            }
            p    = q;
            left = right;
        }
    }
    if (!std::isfinite(reach)) {
        return {};
    }
    return reach;
}

/**
 * @brief Measures the largest exit through the round bars covering the member end.
 * @param end Reference end of the member.
 * @param toward Direction of extension.
 * @param sections Borrowed rectangles bounding the section.
 * @param rounds Borrowed finite bar axes and positive radii.
 * @param most Nonnegative maximum extension.
 * @return Reach clamped to the extension limit or no value for invalid inputs.
 */
std::optional<double> ReachThroughRounds(
    glm::dvec3                  end,
    glm::dvec3                  toward,
    std::span<const SectionBox> sections,
    std::span<const RoundBar>   rounds,
    double                      most) noexcept {
    const auto t = Direction(toward);
    if (!t || !Detail::Finite(end) || !ValidSections(sections) ||
        !(most >= 0. && std::isfinite(most))) {
        return {};
    }
    double reach = 0.;
    for (const auto& bar : rounds) {
        if (!Detail::Finite(bar.start_) || !Detail::Finite(bar.end_) ||
            !(bar.radius_ > 0. && std::isfinite(bar.radius_))) {
            return {};
        }
        const auto axis = bar.end_ - bar.start_;
        const auto unit = Direction(axis);
        if (!unit) {
            continue;
        }
        const auto along =
            std::clamp(glm::dot(end - bar.start_, axis) / glm::dot(axis, axis), 0., 1.);
        if (glm::distance(end, bar.start_ + along * axis) > bar.radius_) {
            continue;
        }

        /*
         * Drop the axial component. The far intersection on each projected
         * edge is a linear term plus the square root of a quadratic.
         */
        const auto   project = [&](Point v) { return v - *unit * glm::dot(v, *unit); };
        const auto   ray     = project(*t);
        const double speed   = glm::dot(ray, ray);
        if (speed <= kParallel) {
            continue;
        }
        const double limit = speed * bar.radius_ * bar.radius_;
        const auto   take  = [&](Point p) {
            const auto   cross = glm::cross(ray, p);
            const double d     = limit - glm::dot(cross, cross);
            if (d >= 0.) {
                const double s = (std::sqrt(d) - glm::dot(ray, p)) / speed;
                if (std::isfinite(s)) {
                    reach = std::max(reach, s);
                }
            }
        };
        take(project(end - bar.start_));
        for (const auto& rect : sections) {
            Point p = rect.back();
            for (auto next : rect) {
                const auto   q = project(p - bar.start_), edge = project(next - p);
                const auto   m = glm::cross(ray, q), k = glm::cross(ray, edge);
                const double b = glm::dot(ray, edge), kk = glm::dot(k, k), mk = glm::dot(m, k),
                             mm     = glm::dot(m, m);
                const auto evaluate = [&](double u) {
                    if (u >= 0. && u <= 1.) {
                        take(q + u * edge);
                    }
                };

                /*
                 * Stream the endpoints, stationary points and tangencies.
                 * Evaluate both roots on the original exit function so that
                 * squaring the derivative cannot manufacture a larger exit.
                 */
                const auto roots = [&](double a, double linear, double constant) {
                    if (a <= 1.e-300) {
                        return;
                    }
                    evaluate(-linear / (2. * a));
                    const double disc = linear * linear - 4. * a * constant;
                    if (disc >= 0.) {
                        const double root = std::sqrt(disc);
                        evaluate((-linear - root) / (2. * a));
                        evaluate((-linear + root) / (2. * a));
                    }
                };
                take(q);
                take(q + edge);
                roots(kk * (kk + b * b), 2. * mk * (kk + b * b), mk * mk - b * b * (limit - mm));
                roots(kk, 2. * mk, mm - limit);
                p = next;
            }
        }
    }
    return std::min(most, reach);
}

}
