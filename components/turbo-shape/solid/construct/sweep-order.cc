/**
 * @file sweep-order.cc
 * @brief Tracks which planar sweep wall kept the joint edge during sewing.
 * @details C++20 adaptation of SolidCore's linear sweep and SelectTopologyToKeep. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sweep-order.h"
#include "solid/topo/body-data.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Evaluates the terminal point of a bounded, unit-direction line on [0,1].
 * @details Both CreateLineSegment and the bounded line constructor normalize the axis.
 * Rounding this operation only once can change which wall retains a coincident edge.
 * @param a Start point.
 * @param b Requested endpoint.
 * @return Endpoint of the resulting analytic line.
 */
Point LineEnd(Point a, Point b) {
    const auto delta  = b - a;
    const auto length = glm::length(delta);
    const auto axis   = delta / length;
    return a + length * (axis / glm::length(axis));
}

/**
 * @brief Natural plane of one straight wall before sewing.
 */
struct Wall {
    Point  origin_, tangent_, axis_;
    double width_, height_;

    /**
     * @brief Evaluates the analytic parametrization in its original multiplication order.
     * @param u Fraction along the source line.
     * @param v Fraction of the extrusion height.
     * @return Point on the support rectangle.
     */
    Point At(double u, double v) const {
        return origin_ + u * tangent_ * width_ + v * axis_ * height_;
    }

    /**
     * @brief Measures the residual of a clamped point projection.
     * @param p Spatial point on a neighbor.
     * @return Point-to-plane drop distance.
     */
    double Drop(Point p) const {
        const auto d = p - origin_;
        const auto u = std::clamp(glm::dot(tangent_, d) / width_, 0., 1.);
        const auto v = std::clamp(glm::dot(axis_, d) / height_, 0., 1.);
        return glm::distance(p, At(u, v));
    }

    /**
     * @brief Specializes the line versus plane distance test to the two endpoints.
     * @param u Longitudinal side of this wall.
     * @param other Adjacent wall.
     * @return Maximum drop distance from this wall's candidate edge to the other.
     */
    double Gap(double u, const Wall& other) const {
        const auto root = At(u, 0.);
        return std::max(other.Drop(root), other.Drop(LineEnd(root, At(u, 1.))));
    }
};

/**
 * @brief Recovers the plane from the input line, before local section projection.
 * @param curve Original two-control line.
 * @param axis Unit sweep axis.
 * @param height Original distance.
 * @return The unsown plane used by the analytic linear sweep.
 */
Wall Plane(const Curve& curve, Point axis, double height) {
    const auto p = curve.Controls().front(), q = curve.Controls().back();
    const auto a       = Point(p) / p.w;
    const auto tangent = LineEnd(a, Point(q) / q.w) - a;
    const auto width   = glm::length(tangent);
    return {a, tangent / width, axis, width, height};
}

/**
 * @brief Parameter along the unit diagonal used when sewing coincident vertices.
 * @param p Pre-stitch vertex.
 * @return Its insertion-sort key.
 */
double Station(Point p) {
    const auto unit = Point(1.) / std::sqrt(3.);
    return glm::dot(p, unit);
}

/**
 * @brief Remembers the edge retained by the plane-to-plane stitch for each profile junction.
 * @details When drops agree, coincident vertices are visited in diagonal order. At the
 * running maximum equal keys append, otherwise the new key precedes the old one. A running
 * maximum suffices because only the relative order of the two adjacent walls is needed.
 * @param section Verified cap, already normalized for outward orientation.
 * @param region Cap coordinates before winding normalization.
 * @param lines Unprojected spatial source lines.
 * @param direction Source sweep direction.
 * @param distance Extrusion length.
 */
void Record(
    Section&               section,
    const Region&          region,
    std::span<const Curve> lines,
    Point                  direction,
    double                 distance) {
    if (section.points_.size() != lines.size()) {
        return;
    }
    const auto unit = direction / glm::length(direction);
    const auto axis = unit / glm::length(unit);
    auto       high = -std::numeric_limits<double>::infinity();
    auto&      bits = section.sweep_order_;
    for (std::size_t r = 1; r < section.offsets_.size(); ++r) {
        const auto  start = section.offsets_[r - 1], end = section.offsets_[r];
        const auto& ring     = r == 1 ? region.outer_ : region.holes_[r - 2];
        const bool  reverse  = section.points_[start + 1] != ring[1];
        auto        incoming = Plane(lines[start], axis, distance);
        for (auto i = start; i < end; ++i) {
            const auto j        = i + 1 == end ? start : i + 1;
            const auto outgoing = Plane(lines[j], axis, distance);
            const auto a = incoming.At(1., 0.), b = outgoing.At(0., 0.);
            const auto pa = Station(a), pb = Station(b);
            const auto da = incoming.Gap(1., outgoing), db = outgoing.Gap(0., incoming);
            const auto prior = std::max(high, Station(incoming.origin_));
            high =
                std::max({prior, pa, Station(incoming.At(0., 1.)), Station(incoming.At(1., 1.))});
            const bool first = pa < pb || (pa == pb && (j == start ? pa < prior : pb >= high));
            const bool keep  = da < db || (da == db && first);
            // A normalized prism visits the incoming wall first except at the loop seam.
            if (keep != ((j != start) != reverse)) {
                const auto index = reverse && j != start ? end - (j - start) : j;
                if (bits.empty()) {
                    bits.resize((lines.size() + 63) / 64);
                }
                bits[index / 64] |= std::uint64_t{1} << (index % 64);
            }
            incoming = outgoing;
        }
    }
}
}

Body SweepOrder::Make(
    const Region&          region,
    double                 height,
    std::span<const Curve> lines,
    Point                  direction,
    double                 distance) {
    auto       section = std::make_shared<Section>();
    const auto status  = PrepareSection(region, *section);
    if (status != BodyStatus::SUCCESS) {
        return Body(status);
    }
    Record(*section, region, lines, direction, distance);
    auto data         = std::make_shared<BodyData>();
    data->section_    = std::move(section);
    const auto result = SweepSection(*data, height);
    return result == BodyStatus::SUCCESS ? Body(std::move(data)) : Body(result);
}

glm::uvec2 SweepOrder::Supports(const Body& body, std::size_t edge) noexcept {
    auto        pair = body.Shell().edges_[edge];
    const auto& s    = body.data_->section_;
    if (s && !s->sweep_order_.empty()) {
        const auto n = s->points_.size();
        if (edge >= 2 * n && edge < 3 * n) {
            const auto i = edge - 2 * n;
            if (s->sweep_order_[i / 64] & (std::uint64_t{1} << (i % 64))) {
                std::swap(pair.x, pair.y);
            }
        }
    }
    return pair;
}

}
