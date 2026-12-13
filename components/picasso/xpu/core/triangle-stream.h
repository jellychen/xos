/**
 * @file triangle-stream.h
 * @brief Shared solid and feather triangle packing.
 */

#ifndef XOS_PICASSO_XPU_CORE_TRIANGLE_STREAM_H
#define XOS_PICASSO_XPU_CORE_TRIANGLE_STREAM_H

#include "instance.h"
#include "../../geometry/path.h"

#include <algorithm>
#include <stdexcept>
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
     * @brief Horizontal sample tie adjustment in device pixels, zero for analytic coverage.
     */
    double bias_ = 0;

    /**
     * @brief Clip origin in X, or zero when capturing untransformed test vertices.
     */
    double origin_x_ = -1;

    /**
     * @brief Clip origin in Y, or zero when capturing untransformed test vertices.
     */
    double origin_y_ = 1;

    /**
     * @brief Grow geometrically when appending independent meshes to a shared draw batch.
     * @param count Maximum number of additional triangles in this path.
     * @throws std::length_error If the batch would exceed addressable storage.
     * @throws std::bad_alloc On upload storage allocation failure.
     */
    void Reserve(std::size_t count) const {
        if (count > output_.max_size() - output_.size()) {
            throw std::length_error("Triangle stream exceeds addressable storage");
        }
        const auto required = output_.size() + count;
        if (required > output_.capacity()) {
            output_.reserve(std::max(required, output_.capacity() + output_.capacity() / 2));
        }
    }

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
        const auto x = [&](Point p) { return float((p.x_ + bias_) * sx_ + origin_x_); };
        const auto y = [&](Point p) { return float(p.y_ * sy_ + origin_y_); };
        output_.push_back({
            {x(a), x(b), x(c), x(d)},
            {y(a), y(b), y(c), y(d)},
            color_, coverage
        });
    }
};

}

#endif
