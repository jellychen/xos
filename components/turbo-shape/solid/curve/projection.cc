/**
 * @file projection.cc
 * @brief Projects planar control splines between world frames and preserves linear extrema.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "projection.h"

#include "drawing-angle.h"
#include "projection-net.h"
#include "solid/sketch/arc.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Coordinate roundoff per elementary operation.
 */
constexpr double kEpsilon = std::numeric_limits<double>::epsilon();

/**
 * @brief Computes a scale for affine projection roundoff before fitting.
 * @param source Source frame.
 * @param target Target frame.
 * @param points Original samples.
 * @return Largest input magnitude including translation.
 */
double Scale(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points) noexcept {
    double scale = glm::length(source.origin_) + glm::length(target.origin_);
    for (auto p : points) {
        scale = std::max(scale, SketchDistance({}, p));
    }
    return scale;
}

/**
 * @brief Retains a spline or verifies its entire point or line image.
 * @param points Owned projected poles.
 * @param degree Requested degree.
 * @param knots Explicit knots or empty for uniform spacing.
 * @param weights Explicit weights or empty for a polynomial.
 * @param scale Scale of original coordinates.
 * @param collapse Enable rank reduction at roundoff scale.
 * @param limit Exclusive sketch coordinate bound.
 * @return Exact projected geometry or no value for invalid input.
 */
std::optional<SketchProjection> Classify(
    std::vector<glm::dvec2>&& points,
    unsigned                  degree,
    std::span<const double>   knots,
    std::span<const double>   weights,
    double                    scale,
    bool                      collapse,
    double                    limit) {
    const auto valid = [&](glm::dvec2 p) { return std::abs(p.x) < limit && std::abs(p.y) < limit; };
    if (!degree || degree > 9 || points.size() < 2 || points.size() > 16384 ||
        !std::isfinite(limit) || !std::ranges::all_of(points, valid)) {
        return {};
    }
    const bool           implicit = knots.empty();
    const unsigned       actual = implicit ? std::min(degree, unsigned(points.size() - 1)) : degree;
    std::optional<Basis> uniform;
    if (implicit) {
        if (!weights.empty()) {
            return {};
        }
        uniform = Basis::Uniform(actual, points.size());
        if (!uniform) {
            return {};
        }
        knots = uniform->Knots();
    }
    if (!CheckControl(points.size(), actual, knots, weights)) {
        return {};
    }
    if (collapse) {
        for (auto p : points) {
            scale = std::max(scale, SketchDistance({}, p));
        }
        const auto extent =
            LinearImage(points, actual, knots, weights, std::max(scale, 1.) * 64. * kEpsilon);
        if (!extent) {
            return {};
        }
        if (const auto* line = std::get_if<PlanarLine>(&*extent)) {
            if (!valid((*line)[0]) || !valid((*line)[1])) {
                return {};
            }
            if (SketchDistance((*line)[0], (*line)[1]) <= 1.e-7) {
                return (*line)[0];
            }
            return *line;
        }
    }
    return ProjectedSpline{
        std::move(points),
        {  knots.begin(),   knots.end()},
        {weights.begin(), weights.end()},
        degree,
        implicit
    };
}

/**
 * @brief Merges collinear images of one connected source, including retraced portions.
 * @param items Mutable images in original curve order.
 */
void Coalesce(std::vector<SketchProjection>& items) {
    if (items.size() < 2) {
        return;
    }
    std::vector<glm::dvec2> ends;
    ends.reserve(items.size() * 2);
    for (const auto& item : items) {
        if (const auto* point = std::get_if<glm::dvec2>(&item)) {
            ends.push_back(*point);
        } else if (const auto* line = std::get_if<PlanarLine>(&item)) {
            ends.insert(ends.end(), line->begin(), line->end());
        } else {
            return;
        }
    }
    const auto origin = ends.front();
    glm::dvec2 axis{};
    double     scale = 1., length = 0.;
    for (auto p : ends) {
        scale            = std::max(scale, SketchDistance({}, p));
        const auto delta = p - origin;
        const auto size  = SketchDistance({}, delta);
        if (size >= length) {
            length = size;
            axis   = delta;
        }
    }
    if (length <= 1.e-9) {
        items.assign(1, origin);
        return;
    }
    axis /= length;
    double lo = 0., hi = 0.;
    for (auto p : ends) {
        const auto d = p - origin;
        if (std::abs(axis.x * d.y - axis.y * d.x) > 128. * scale * kEpsilon) {
            return;
        }
        const auto u = glm::dot(d, axis);
        lo           = std::min(lo, u);
        hi           = std::max(hi, u);
    }
    if (hi - lo <= 1.e-7) {
        items.assign(1, origin);
    } else {
        items.assign(1, PlanarLine{origin + axis * lo, origin + axis * hi});
    }
}
}

/**
 * @brief Identifies a control net charged against the shared large-edge budget.
 * @param curve Native spatial spline.
 * @return True above 4096 native controls.
 */
bool IsBigNet(const Curve& curve) noexcept {
    return curve.Controls().size() > 4096;
}

/**
 * @brief Compares plane normals at the sketch angular thresholds.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @return Orientation and rank information.
 */
PlaneRelation RelatePlanes(const PlaneForm& source, const PlaneForm& target) noexcept {
    const auto   a = glm::cross(source.du_, source.dv_), b = glm::cross(target.du_, target.dv_);
    const double cosine = glm::dot(a, b);
    return {glm::length(glm::cross(a, b)) < 1.e-9, std::abs(cosine) <= 64. * kEpsilon, cosine < 0.};
}

/**
 * @brief Applies a single affine map to a sequence of sketch points.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Borrowed source coordinates.
 * @return Projected target-plane coordinates in input order.
 */
std::vector<glm::dvec2> ProjectPoints(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points) {
    const auto local = [&](glm::dvec3 v) {
        return glm::dvec2(glm::dot(v, target.du_), glm::dot(v, target.dv_));
    };
    const auto offset = local(source.origin_ - target.origin_), u = local(source.du_),
               v = local(source.dv_);
    std::vector<glm::dvec2> result;
    result.reserve(points.size());
    for (const auto p : points) {
        result.push_back(offset + p.x * u + p.y * v);
    }
    return result;
}

/**
 * @brief Projects a control spline and checks its resulting sketch representation.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Borrowed Cartesian control points.
 * @param degree Requested degree from one through nine.
 * @param knots Full clamped knots or empty for an implicit uniform curve.
 * @param weights Positive weights with explicit knots, empty for polynomial curves.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Owned projected geometry or no value when the representation is invalid.
 */
std::optional<SketchProjection> ProjectControl(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points,
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const double>     weights,
    bool                        collapse,
    double                      maxCoord) {
    return Classify(
        ProjectPoints(source, target, points),
        degree,
        knots,
        weights,
        Scale(source, target, points),
        collapse,
        maxCoord);
}

/**
 * @brief Projects a connected cubic chain and combines its complete linear image.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param pieces Connected cubic Bezier control arrays.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Ordered geometry or no value when any piece fails.
 */
std::optional<std::vector<SketchProjection>> ProjectBeziers(
    const PlaneForm&             source,
    const PlaneForm&             target,
    std::span<const PlanarCubic> pieces,
    bool                         collapse,
    double                       maxCoord) {
    std::vector<SketchProjection> images;
    images.reserve(pieces.size());
    for (const auto& piece : pieces) {
        auto image = ProjectControl(source, target, piece, 3, {}, {}, collapse, maxCoord);
        if (!image) {
            return {};
        }
        images.push_back(std::move(*image));
    }
    Coalesce(images);
    return images;
}

/**
 * @brief Fits in the original plane before projecting the cubic controls.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Source interpolation samples.
 * @param periodic Use periodic end conditions for an explicitly closed input.
 * @param limit Maximum controls per output spline.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Exact projected fit pieces or no value on fitting or classification failure.
 */
std::optional<std::vector<SketchProjection>> ProjectFit(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points,
    bool                        periodic,
    std::size_t                 limit,
    bool                        collapse,
    double                      maxCoord) {
    const auto fit = FitSplines(points, periodic, limit);
    if (!fit) {
        return {};
    }
    const auto                    scale = Scale(source, target, points);
    std::vector<SketchProjection> images;
    images.reserve(fit->size());
    std::vector<glm::dvec2> controls;
    for (const auto& s : *fit) {
        controls.clear();
        controls.reserve(s.Controls().size());
        for (auto h : s.Controls()) {
            controls.emplace_back(h);
        }
        auto image = Classify(
            ProjectPoints(source, target, controls),
            s.Space().Degree(),
            s.Space().Knots(),
            {},
            scale,
            collapse,
            maxCoord);
        if (!image) {
            return {};
        }
        images.push_back(std::move(*image));
    }
    Coalesce(images);
    return images;
}

/**
 * @brief Projects a connected circle chain to an ellipse, rational conics or a complete line.
 * @param source Orthonormal source plane.
 * @param target Orthonormal projection plane.
 * @param arcs Ordered arcs on one circle, turning in the same direction.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Ordered exact images or no value for an invalid chain or failed classification.
 */
std::optional<std::vector<SketchProjection>> ProjectArcs(
    const PlaneForm&             source,
    const PlaneForm&             target,
    std::span<const CircularArc> arcs,
    double                       maxCoord) {
    constexpr double kTurn = 2. * std::numbers::pi;
    if (arcs.empty() || !(maxCoord > 0. && std::isfinite(maxCoord))) {
        return {};
    }
    const auto& first = arcs.front();
    if (!(first.radius_ > 0. && std::isfinite(first.radius_))) {
        return {};
    }
    double total = 0., previous = first.start_;
    for (const auto& arc : arcs) {
        const auto gap = std::remainder(arc.start_ - previous, kTurn);
        if (arc.center_ != first.center_ || arc.radius_ != first.radius_ ||
            !(std::abs(gap) <= 64. * kEpsilon * kTurn) || !(std::abs(arc.sweep_) > 0.) ||
            std::signbit(arc.sweep_) != std::signbit(first.sweep_)) {
            return {};
        }
        total += arc.sweep_;
        previous = arc.start_ + arc.sweep_;
    }
    if (!(std::abs(total) <= kTurn * (1. + 64. * kEpsilon))) {
        return {};
    }

    const auto   a = glm::cross(source.du_, source.dv_), b = glm::cross(target.du_, target.dv_);
    const double minor = first.radius_ * std::min(std::abs(glm::dot(a, b)), 1.);
    const auto   local = [&](glm::dvec3 v) {
        return glm::dvec2(glm::dot(v, target.du_), glm::dot(v, target.dv_));
    };
    const auto world = [&](glm::dvec2 p) {
        return source.origin_ + source.du_ * p.x + source.dv_ * p.y + a * 0.;
    };
    const auto                    origin = world(first.center_);
    const auto                    center = local(origin - target.origin_);
    std::vector<SketchProjection> images;
    if (std::abs(std::abs(total) - kTurn) <= 64. * kEpsilon && minor > 1.e-9) {
        const auto line      = glm::cross(a, b);
        const auto direction = glm::length(line) > 1.e-9 ? line / glm::length(line) : source.du_;
        const auto major     = local(direction) * first.radius_;
        const glm::dvec2 extent(
            std::hypot(major.x, major.y * minor / first.radius_),
            std::hypot(major.y, major.x * minor / first.radius_));
        if (!(std::abs(center.x) + extent.x < maxCoord &&
              std::abs(center.y) + extent.y < maxCoord)) {
            return {};
        }
        images.emplace_back(ProjectedEllipse{
            center, local(origin + direction * first.radius_ - target.origin_), minor});
        return images;
    }

    /*
     * Quarter-turn bounds keep every middle weight positive. A view
     * along the plane first reduces each segment to its full extent.
     */
    const auto scale = glm::length(source.origin_) + glm::length(target.origin_);
    const auto at    = [&](double angle, double radius) {
        const auto p = first.center_ + Detail::DrawingDirection(angle) * radius;
        return local(world(p) - target.origin_);
    };
    for (const auto& arc : arcs) {
        const unsigned count = std::max(1u, unsigned(std::ceil(4. * std::abs(arc.sweep_) / kTurn)));
        const auto     step = arc.sweep_ / count, w = Detail::DrawingDirection(step * .5).x;
        for (unsigned i = 0; i < count; ++i) {
            const double from = arc.start_ + i * step, to = arc.start_ + (i + 1) * step;
            const auto   p = at(from, arc.radius_), q = at(.5 * (from + to), arc.radius_ / w),
                       r = at(to, arc.radius_);
            auto piece   = Classify(
                {p, q, r},
                2,
                std::array{0., 0., 0., 1., 1., 1.},
                std::array{1., w, 1.},
                scale,
                true,
                maxCoord);
            if (!piece) {
                return {};
            }
            if (std::holds_alternative<ProjectedSpline>(*piece) &&
                std::min({SketchDistance(p, q), SketchDistance(p, r), SketchDistance(q, r)}) >
                    1.e-7) {
                images.emplace_back(ProjectedConic{p, q, r, w / (1. + w)});
            } else {
                images.push_back(std::move(*piece));
            }
        }
    }
    Coalesce(images);
    return images;
}

namespace {

/**
 * @brief Debits all optional merges before the first mandatory classification.
 * @param plane Target plane.
 * @param pieces Ordered input.
 * @param limit Maximum controls per spline.
 * @param maxCoord Exclusive coordinate bound.
 * @param nets Optional body-wide budget.
 * @return All classified images or no value on failure.
 */
std::optional<std::vector<SketchProjection>> ClassifyDrawing(
    const PlaneForm&             plane,
    std::span<const PlanarPiece> pieces,
    std::size_t                  limit,
    double                       maxCoord,
    std::size_t*                 nets) {
    std::vector<unsigned char> paid;
    if (nets) {
        paid.resize(pieces.size());
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (auto* s = std::get_if<ProjectedSpline>(&pieces[i]); s && !s->implicit_) {
                const auto cost = Detail::MergeCost(*s);
                if (cost <= *nets) {
                    *nets -= cost;
                    paid[i] = 1;
                }
            }
        }
    }

    std::vector<SketchProjection> images;
    images.reserve(pieces.size());
    const auto   finite = [](glm::dvec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    const double scale  = glm::length(plane.origin_);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto& piece = pieces[i];
        if (const auto* line = std::get_if<PlanarLine>(&piece)) {
            if (!finite(line->front()) || !finite(line->back())) {
                return {};
            }
            if (SketchDistance(line->front(), line->back()) <= 1.e-7) {
                images.emplace_back(line->front());
            } else {
                images.emplace_back(*line);
            }
        } else if (const auto* arc = std::get_if<CircularArc>(&piece)) {
            if (!finite(arc->center_) || !(arc->radius_ > 0.) || !std::isfinite(arc->radius_) ||
                !std::isfinite(arc->start_) || !std::isfinite(arc->sweep_)) {
                return {};
            }
            images.emplace_back(*arc);
        } else {
            const auto& s = std::get<ProjectedSpline>(piece);
            if (s.implicit_) {
                if (s.points_.size() != std::size_t(s.degree_) + 1 || !s.weights_.empty()) {
                    return {};
                }
                auto image =
                    Classify(std::vector(s.points_), s.degree_, {}, {}, scale, true, maxCoord);
                if (!image) {
                    return {};
                }
                images.push_back(std::move(*image));
                continue;
            }
            auto spans = Detail::DrawingSpans(s, limit, !nets || paid[i]);
            if (!spans) {
                return {};
            }
            for (auto& part : *spans) {
                auto image = Classify(
                    std::move(part.points_),
                    part.degree_,
                    part.knots_,
                    part.weights_,
                    scale,
                    true,
                    maxCoord);
                if (!image) {
                    return {};
                }
                images.push_back(std::move(*image));
            }
        }
    }
    Coalesce(images);
    return images;
}
}

/**
 * @brief Classifies projected spans and merges compatible lines.
 * @param plane Target orthonormal frame.
 * @param pieces Planar spans in traversal order.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images in order or no value on refusal. Unaffordable optional merges are skipped.
 */
std::optional<std::vector<SketchProjection>> ClassifyPieces(
    const PlaneForm&             plane,
    std::span<const PlanarPiece> pieces,
    std::size_t                  limit,
    double                       maxCoord) {
    return ClassifyDrawing(plane, pieces, limit, maxCoord, nullptr);
}

/**
 * @brief Classifies projected spans and merges compatible lines.
 * @param plane Target orthonormal frame.
 * @param pieces Planar spans in traversal order.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Images in order or no value on refusal. Unaffordable optional merges are skipped.
 */
std::optional<std::vector<SketchProjection>> ClassifyPiecesWithin(
    const PlaneForm&             plane,
    std::span<const PlanarPiece> pieces,
    std::size_t                  limit,
    double                       maxCoord,
    std::size_t&                 nets) {
    return ClassifyDrawing(plane, pieces, limit, maxCoord, &nets);
}

}
