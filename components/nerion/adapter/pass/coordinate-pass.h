/**
 * @file coordinate-pass.h
 * @brief Resolve visible construction planes against a retained camera depth image.
 */

#ifndef NXR_ADAPTER_PASS_COORDINATE_PASS_H
#define NXR_ADAPTER_PASS_COORDINATE_PASS_H

#include "../../core/matrix.h"
#include "../../renderable/coordinate.h"

#include <array>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Snapshot a grid at paint time and bind its images when composing the View.
 * @details One pass evaluates all enabled planes together. The 128-byte block fits
 * the minimum Vulkan push constant limit without a separate uniform allocation.
 */
struct CoordinatePass {
    /**
     * @brief Previous linear color, distinct output and original depth attachment indices.
     */
    unsigned source_{};
    unsigned target_{};
    unsigned depth_{};

    /**
     * @brief Four local camera vectors, three center/spacing/fade records and a stroke palette.
     */
    std::array<float, 32> controls_{};

    /**
     * @brief Capture per-camera controls without retaining a scene node or borrowing its fields.
     * @param grid Live editor guide.
     * @param localToView Accumulated transform from grid coordinates into camera space.
     * @param projection Camera projection including the View's clip adjustment.
     * @param height Logical height covered by the adjusted projection.
     * @param pixelRatio Physical raster pixels per logical unit.
     * @param opacity Product of this node's opacity and its ancestors' opacity.
     * @return A detached snapshot, empty when hidden or collapsed.
     */
    [[nodiscard]] static std::optional<CoordinatePass> Prepare(
        const Coordinate& grid,
        const Matrix&     localToView,
        const Matrix&     projection,
        float             height,
        float             pixelRatio,
        float             opacity) noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
