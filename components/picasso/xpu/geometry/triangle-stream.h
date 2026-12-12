/**
 * @file triangle-stream.h
 * @brief Shared solid and feather triangle packing.
 */

#ifndef XOS_PICASSO_XPU_GEOMETRY_TRIANGLE_STREAM_H
#define XOS_PICASSO_XPU_GEOMETRY_TRIANGLE_STREAM_H

#include "instance.h"
#include "../../geometry/path.h"

#include <algorithm>
#include <span>
#include <vector>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Stream paired triangles directly into a painter-ordered GPU upload.
 */
struct TriangleStream {
    /**
     * @brief Borrowed stream receiving disjoint coverage intervals.
     */
    std::vector<Instance>& output_;

    /**
     * @brief Device-to-clip horizontal and vertical scales.
     */
    double sx_, sy_;

    /**
     * @brief Premultiplied color before interpolating vertex coverage.
     */
    std::uint32_t color_;

    /**
     * @brief Map four device vertices into a GPU triangle strip.
     * @param a First opaque vertex.
     * @param b Second opaque vertex.
     * @param c Third vertex.
     * @param d Fourth vertex.
     * @param coverage Packed vertex coverage in draw order.
     * @throws std::bad_alloc On stream growth.
     */
    void Emit(Point a, Point b, Point c, Point d, std::uint32_t coverage) const {
        const auto x = [&](Point p) { return float(p.x_ * sx_ - 1); };
        const auto y = [&](Point p) { return float(p.y_ * sy_ + 1); };
        output_.push_back({
            {x(a), x(b), x(c), x(d)},
            {y(a), y(b), y(c), y(d)},
            color_, coverage
        });
    }

    /**
     * @brief Pack adjacent triangles of a convex contour into four-vertex strips.
     * @param points Convex ring without a duplicate closing vertex.
     * @throws std::bad_alloc On stream growth.
     */
    void Fan(std::span<const Point> points) const {
        /*
         * A final unpaired triangle repeats its last vertex to suppress the second primitive.
         */
        for (std::size_t i = 1; i + 1 < points.size(); i += 2) {
            Emit(
                points[i],
                points[i + 1],
                points[0],
                points[std::min(i + 2, points.size() - 1)],
                0xffffffffu);
        }
    }
};

}

#endif
