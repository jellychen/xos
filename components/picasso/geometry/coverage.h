/**
 * @file coverage.h
 * @brief Analytic coverage contribution of one trapezoid to a pixel row.
 */

#ifndef XOS_PICASSO_GEOMETRY_COVERAGE_H
#define XOS_PICASSO_GEOMETRY_COVERAGE_H

#include "rasterize.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Adds geometric pixel area using edge integrals and full-span differences.
 * @param span Filled trapezoid intersecting the row.
 * @param y Row origin in image pixels.
 * @param left Horizontal origin of the buffers in image pixels.
 * @param coverage Accumulated explicit coverage areas, one per pixel.
 * @param deltas Signed coverage changes for fully covered column spans and one sentinel.
 * @param touched Bit mask marking the start and end of each contribution.
 */
void AccumulateRow(
    const Trapezoid&         span,
    int                      y,
    int                      left,
    std::span<double>        coverage,
    std::span<double>        deltas,
    std::span<std::uint64_t> touched) noexcept;

/**
 * @brief Quantizes analytic coverage once for the compositor.
 * @param area Covered area within one pixel.
 * @return Coverage byte in [0, 255].
 */
[[nodiscard]] inline unsigned QuantizeCoverage(double area) noexcept {
    /*
     * Interpolating an edge across a power-of-two coordinate changes the
     * available precision. A line through the exact sample center can then
     * round to 127 in device space and 128 in the translated coverage cache.
     * Resolve ties upward within one coordinate ulp at the path domain limit.
     */
    constexpr double kAreaRoundoff = 1048576.0 * std::numeric_limits<double>::epsilon();
    return static_cast<unsigned>(
        std::clamp(area, 0.0, 1.0) * 255.0 + (0.5 + 255.0 * kAreaRoundoff));
}

/**
 * @brief Emits a single trapezoid's disjoint pixel runs without touching scanline buffers.
 * @param span Filled trapezoid.
 * @param y Row origin in image pixels.
 * @param left Left clip edge in image pixels.
 * @param right Exclusive right clip edge in image pixels.
 * @param data User data forwarded to the writer.
 * @param writer Callback receiving visible coverage regions.
 */
void EmitTrapezoidRow(
    const Trapezoid& span,
    int              y,
    int              left,
    int              right,
    void*            data,
    CoverageWriter   writer);

/**
 * @brief Emits a consecutive run of rows from a single trapezoid.
 * @param span Trapezoid with no other contributors over the row range.
 * @param first First intersected row.
 * @param end Exclusive row limit no greater than the bottom ordinate.
 * @param left Inclusive clip column.
 * @param right Exclusive clip column.
 * @param data Writer context.
 * @param writer Consumer of covered pixel runs.
 */
void EmitTrapezoidRows(
    const Trapezoid& span,
    int              first,
    int              end,
    int              left,
    int              right,
    void*            data,
    CoverageWriter   writer);

}

#endif
