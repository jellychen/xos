/**
 * @file line-2.cc
 * @brief Builds wide-line instance buffers and computes distances for dashed materials.
 */

#include "line-2.h"
#include "wide-line-geometry.h"

#include <glm/common.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Compute a finite midpoint without overflowing at extreme endpoint coordinates.
 * @param low Componentwise minimum of the endpoints.
 * @param high Componentwise maximum of the endpoints.
 * @return Bound with the same midpoint used for transparent line sorting.
 */
GeometryBounds LineBounds(const glm::vec3& low, const glm::vec3& high) noexcept {
    return {
        {low.x, low.y, low.z},
        {high.x, high.y, high.z},
        {std::midpoint(low.x, high.x), std::midpoint(low.y, high.y), std::midpoint(low.z, high.z)}
    };
}

/**
 * @brief Pack a path's endpoints and preserve its authored traversal order.
 * @param points Local-space positions and optional linear colors.
 * @param topology Connectivity for consuming the vertices.
 * @return Packed segment endpoints ready for the geometry constructor.
 * @throws std::invalid_argument If the topology or source vertices are invalid.
 * @throws std::length_error If the count exceeds the signed GLES instance limit.
 */
[[nodiscard]] std::vector<LineSegment> BuildWideLineSegments(
    std::span<const PointVertex> points,
    PrimitiveTopology            topology) {
    const bool pairs = topology == PrimitiveTopology::LINE_SEGMENTS;
    const bool loop  = topology == PrimitiveTopology::LINE_LOOP;
    if (points.size() < 2 || (pairs && points.size() % 2 != 0) ||
        (!pairs && !loop && topology != PrimitiveTopology::LINE_STRIP)) {
        throw std::invalid_argument("Wide line path has invalid topology or vertex count");
    }
    // Independent segments consume two endpoints. Open paths stop at the last vertex.
    const auto count = pairs ? points.size() / 2 : points.size() - std::size_t(!loop);
    if (count > std::size_t(std::numeric_limits<int>::max())) {
        throw std::length_error("Wide line geometry exceeds the native instance count");
    }
    std::vector<LineSegment> segments;
    segments.reserve(count);
    // A loop ends with a segment to vertex zero, including its authored closing color.
    for (std::size_t i = 0; i < count; ++i) {
        const auto  first = i * (pairs ? 2 : 1);
        const auto& start = points[first];
        const auto& end   = points[(first + 1) % points.size()];
        LineSegment segment{start.position_, end.position_, start.color_, end.color_};
        if (!pairs && (loop || i != 0)) {
            segment.previous_     = points[first == 0 ? points.size() - 1 : first - 1].position_;
            segment.has_previous_ = 1.0f;
        }
        if (!pairs && (loop || i + 1 < count)) {
            segment.next_     = points[(first + 2) % points.size()].position_;
            segment.has_next_ = 1.0f;
        }
        segments.push_back(segment);
    }
    return segments;
}

}  // namespace

/**
 * @brief Retain endpoints and precompute stable distances and a transparent sort center.
 * @param segments Endpoints and linear colors laid out in instance order.
 * @throws std::invalid_argument If no segments are supplied or coordinates are invalid.
 * @throws std::length_error If the count exceeds the signed GLES instance limit.
 */
Geometry::Geometry(std::vector<LineSegment>&& segments)
    : topology_(PrimitiveTopology::WIDE_LINES), wide_segments_(std::move(segments)) {
    if (wide_segments_.empty()) {
        throw std::invalid_argument("Wide line geometry requires at least one segment");
    }
    if (wide_segments_.size() > std::size_t(std::numeric_limits<int>::max())) {
        throw std::length_error("Wide line geometry exceeds the native instance count");
    }
    const auto firstPoint = wide_segments_.front().start_;
    glm::vec3  low{firstPoint.x_, firstPoint.y_, firstPoint.z_};
    auto       high = low;
    // The double accumulator keeps short dashes stable after a long path.
    double     distance = 0;
    const auto pageSize = std::size_t(kWideLineBoundsPageSize);
    const bool paged    = wide_segments_.size() > pageSize;
    if (paged) {
        wide_line_page_bounds_.reserve((wide_segments_.size() - 1) / pageSize + 1);
    }
    // Bound consecutive ranges during the existing endpoint scan. Preserve dash phase and blend
    // order across page boundaries so different cameras can still share the same vertex buffer.
    for (auto remaining = std::span{wide_segments_}; !remaining.empty();) {
        const auto page  = remaining.first(std::min(pageSize, remaining.size()));
        remaining        = remaining.subspan(page.size());
        const auto start = page.front().start_;
        glm::vec3  pageLow{start.x_, start.y_, start.z_};
        auto       pageHigh = pageLow;
        for (auto& segment : page) {
            wide_line_has_joins_ |= segment.has_previous_ != 0 || segment.has_next_ != 0;
            wide_line_varying_axes_ |= unsigned(segment.start_.x_ != segment.end_.x_) |
                                       (unsigned(segment.start_.y_ != segment.end_.y_) << 1) |
                                       (unsigned(segment.start_.z_ != segment.end_.z_) << 2);
            for (const auto& endpoint : {segment.start_, segment.end_}) {
                if (!std::isfinite(endpoint.x_) || !std::isfinite(endpoint.y_) ||
                    !std::isfinite(endpoint.z_)) {
                    throw std::invalid_argument("Wide line positions must be finite");
                }
                const glm::vec3 position{endpoint.x_, endpoint.y_, endpoint.z_};
                pageLow  = glm::min(pageLow, position);
                pageHigh = glm::max(pageHigh, position);
            }
            // Accumulate the lengths of the strokes, leaving gaps between independent lines out.
            segment.start_distance_ = static_cast<float>(distance);
            distance += std::hypot(
                double(segment.end_.x_) - segment.start_.x_,
                double(segment.end_.y_) - segment.start_.y_,
                double(segment.end_.z_) - segment.start_.z_);
            if (distance > std::numeric_limits<float>::max()) {
                throw std::invalid_argument("Wide line cumulative distance exceeds the GPU range");
            }
            segment.end_distance_ = static_cast<float>(distance);
        }
        low  = glm::min(low, pageLow);
        high = glm::max(high, pageHigh);
        if (paged) {
            wide_line_page_bounds_.push_back(LineBounds(pageLow, pageHigh));
        }
    }
    bounds_ = LineBounds(low, high);
}

/**
 * @brief Keep the shared GPU upload source and its per-instance material.
 * @param geometry Geometry containing a wide-line segment stream.
 * @param material Values copied for this node.
 * @throws std::invalid_argument If the supplied geometry uses another topology.
 */
Line2::Line2(std::shared_ptr<const Geometry> geometry, const LineMaterial& material)
    : material_(material), geometry_(std::move(geometry)) {
    if (!geometry_ || geometry_->WideLineSegments().empty()) {
        throw std::invalid_argument("Line2 requires wide line geometry");
    }
}

/**
 * @brief Construct wide-line geometry directly from existing endpoint vertices.
 * @param points Authored path positions and vertex colors.
 * @param topology Wide line connectivity used to pack the source.
 */
WideLineGeometry::WideLineGeometry(std::span<const PointVertex> points, PrimitiveTopology topology)
    : Geometry(BuildWideLineSegments(points, topology)) {
}

/**
 * @brief Preserve the earlier convenience path for callers using Line2.
 * @param points Authored path positions and vertex colors.
 * @param topology Wide line connectivity used to pack the source.
 * @return Owner of the directly constructed geometry.
 */
std::shared_ptr<const Geometry> Line2::CreateGeometry(
    std::span<const PointVertex> points,
    PrimitiveTopology            topology) {
    return std::make_shared<WideLineGeometry>(points, topology);
}

}  // namespace XOS::Nerion
