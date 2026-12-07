/**
 * @file line-2.cc
 * @brief Builds wide-line instance buffers and computes distances for dashed materials.
 */

#include "line-2.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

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
    // Sort transparent lines about the center of all endpoints, independent of packing order.
    auto low  = wide_segments_.front().start_;
    auto high = low;
    // The double accumulator keeps short dashes stable after a long path.
    double distance = 0;
    // Distances follow each segment rather than the gap between independent segments.
    for (auto& segment : wide_segments_) {
        wide_line_varying_axes_ |= unsigned(segment.start_.x_ != segment.end_.x_) |
                                 (unsigned(segment.start_.y_ != segment.end_.y_) << 1) |
                                 (unsigned(segment.start_.z_ != segment.end_.z_) << 2);
        for (const auto& endpoint : {segment.start_, segment.end_}) {
            if (!std::isfinite(endpoint.x_) || !std::isfinite(endpoint.y_) ||
                !std::isfinite(endpoint.z_)) {
                throw std::invalid_argument("Wide line positions must be finite");
            }
            low = {
                std::min(low.x_, endpoint.x_),
                std::min(low.y_, endpoint.y_),
                std::min(low.z_, endpoint.z_)};
            high = {
                std::max(high.x_, endpoint.x_),
                std::max(high.y_, endpoint.y_),
                std::max(high.z_, endpoint.z_)};
        }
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
    primitive_center_ = {
        std::midpoint(low.x_, high.x_),
        std::midpoint(low.y_, high.y_),
        std::midpoint(low.z_, high.z_)};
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
 * @brief Pack a path's endpoints and preserve its authored traversal order.
 * @param points Local-space positions and optional linear colors.
 * @param topology Connectivity for consuming the vertices.
 * @return Shared immutable segment data ready for the color pass.
 * @throws std::invalid_argument If the topology or source vertices are invalid.
 * @throws std::length_error If the count exceeds the signed GLES instance limit.
 */
std::shared_ptr<const Geometry> Line2::CreateGeometry(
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
    return std::make_shared<Geometry>(std::move(segments));
}

}  // namespace XOS::Nerion
