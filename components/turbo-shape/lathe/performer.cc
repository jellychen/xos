/**
 * @file performer.cc
 * @brief Emits each angular column once and wraps the final sector back to the first.
 */

#include "performer.h"

#include "path-subdivision.h"
#include "soup/soup-creator.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <span>

namespace XOS::TS::Lathe {

namespace {

/**
 * @brief Rejects collapsed rings and edges crossing the rotation axis.
 * @param rows Nonpolar samples without the repeated seam knot.
 * @return True for a finite sequence with distinct neighbors on one side of the axis.
 */
bool ValidRows(std::span<const glm::vec2> rows) {
    if (rows.empty()) {
        return false;
    }
    const bool negative = rows.front().x < 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& point = rows[i];
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || Base::IsZero(point.x) ||
            (point.x < 0) != negative || (i && point == rows[i - 1])) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Constructs a shared-index surface without duplicating the angular seam.
 * @param path Simple radius-height profile.
 * @param segmentsCount Uniform intervals per cubic.
 * @param steps Number of sectors in the complete revolution.
 * @return Owned soup, or null if the sampled strip cannot be represented.
 */
std::shared_ptr<Soup> Performer::Do(const Path& path, size_t segmentsCount, size_t steps) {
    /*
     * Each interval needs at least three indices per sector, including a pole.
     * Bound the products before allocating the samples or narrowing index offsets.
     */
    constexpr size_t kIndexLimit = std::numeric_limits<uint32_t>::max();
    if (path.Empty() || segmentsCount < 2 || steps < 3 ||
        path.CurvesCount() > kIndexLimit / steps / 3 / segmentsCount) {
        return {};
    }

    PathSubdivision sample;
    sample.Performer(path, segmentsCount);
    sample.CorrectOrder();
    const auto&  points = sample.Points();
    const bool   closed = sample.IsClosed();
    const size_t first  = !closed && Base::IsZero(points.front().x);
    const size_t last   = points.size() - (closed || Base::IsZero(points.back().x));
    const auto   rows   = std::span(points).subspan(first, last - first);
    if ((closed && rows.size() < 3) || !ValidRows(rows) || !std::isfinite(points.front().y) ||
        !std::isfinite(points.back().y)) {
        return {};
    }

    /*
     * The two cap fans replace a single quad in each open column. Compute in
     * size_t, then narrow only after checking the complete packed index buffer.
     */
    const size_t corners = 4 * rows.size() + (closed ? 0 : 2);
    if (steps > kIndexLimit / corners) {
        return {};
    }
    const uint32_t stride = static_cast<uint32_t>(rows.size());
    const uint32_t start  = closed ? 0 : 2;
    SoupCreator    builder;
    builder.ReserveVerticesCount(start + steps * stride);
    builder.ReserveFacesCount(steps * (stride + !closed));
    if (!closed) {
        builder.AddVertex(0, 0, points.front().y);
        builder.AddVertex(0, 0, points.back().y);
    }

    /*
     * All points on a meridian share the angle. Storing adjacent columns
     * contiguously makes their corner indices derivable without scratch arrays.
     */
    const float interval = 2.0f * std::numbers::pi_v<float> / static_cast<float>(steps);
    for (size_t column = 0; column < steps; ++column) {
        const float angle = static_cast<float>(column) * interval;
        const float x     = std::cos(angle);
        const float y     = std::sin(angle);
        for (const auto& point : rows) {
            builder.AddVertex(point.x * x, point.x * y, point.y);
        }
    }

    /*
     * Each open sector has two independent triangles. A profile with two axial
     * endpoints and a single interior ring has no quads between those triangles.
     */
    for (uint32_t column = 0; column < steps; ++column) {
        const uint32_t a = start + column * stride;
        const uint32_t b = column + 1 == steps ? start : a + stride;
        if (!closed) {
            builder.AddTriangle(a, b, 0);
        }
        for (uint32_t row = 1; row < stride; ++row) {
            builder.AddQuad(a + row - 1, a + row, b + row, b + row - 1);
        }
        if (closed) {
            builder.AddQuad(a + stride - 1, a, b, b + stride - 1);
        } else {
            builder.AddTriangle(a + stride - 1, 1, b + stride - 1);
        }
    }
    return builder.Build();
}

}
