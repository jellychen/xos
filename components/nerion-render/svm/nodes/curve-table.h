/**
 * @file curve-table.h
 * @brief Share a sampled curve mapping across surface and texture evaluations.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_CURVE_TABLE_H
#define NXR_NERION_RENDER_SVM_NODES_CURVE_TABLE_H

#include "../../shader/shader-node.h"

#include <array>
#include <memory>
#include <span>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable four-channel curve table with independent domains and endpoint slopes.
 */
class CurveTable final {
public:

    /**
     * @brief Number of linear interpolation intervals per channel.
     */
    static constexpr unsigned kIntervals = 256;

    /**
     * @brief Store the rounding residual in its own row at this linear scale.
     */
    static constexpr float kResidualScale = 2048.f;

    /**
     * @brief Build the interpolants and endpoint records for all four curve channels.
     * @param curves Authored control points in increasing input order.
     * @param vector Use the signed vector domain for XYZ curves.
     * @param rgb Compose the combined curve with each color channel for traced hits.
     * @throws std::domain_error If the coordinate or slope cannot be represented.
     */
    CurveTable(const ShaderNode::Curves& curves, bool vector, bool rgb);

    /**
     * @brief Evaluate a filtered coordinate for forward texture baking.
     * @param lane Channel index from zero through three.
     * @param value Coordinate before domain remapping.
     * @return Interpolated channel with linear extension beyond either endpoint.
     */
    [[nodiscard]] float Sample(unsigned lane, float value) const noexcept;

    /**
     * @brief Evaluate a composed trace mapping using the same cells as the device code.
     * @param lane Scalar or output channel.
     * @param value Original coordinate before the combined mapping.
     * @return Linear interpolation or extension of the nearest end cell.
     */
    [[nodiscard]] float SampleTrace(unsigned lane, float value) const noexcept;

    /**
     * @brief Select channels that require a read from the precomposed curve.
     * @param curves Editable knots retained by the same material snapshot.
     * @param lane Requested channel, including the combined RGB input at index three.
     * @return True for a modified output, including channels affected only by the common curve.
     */
    [[nodiscard]] static bool MapsTraceLane(
        const ShaderNode::Curves& curves,
        unsigned                  lane) noexcept {
        return lane < 3 && (curves.Maps(lane) || curves.Maps(3));
    }

    /**
     * @brief Minimum, maximum, left slope and right slope for each lane.
     */
    std::array<glm::vec4, 4> ranges_{};

    /**
     * @brief Linear clamp sampler over 257 texels followed by a row of endpoint records.
     */
    std::shared_ptr<const Texture> image_;

    /**
     * @brief Nearest-filtered main and residual rows for non-affine, off-grid or dense curves.
     * @details Short curves with all bends on the sample grids use direct SVM arithmetic.
     */
    std::shared_ptr<const Texture> trace_image_;

    /**
     * @brief Shared traced interval expressed as its origin and reciprocal sample spacing.
     */
    glm::vec2 trace_grid_{};

    /**
     * @brief Clamp the traced coordinate to the shared interval for horizontal extension.
     */
    bool horizontal_{};

    /**
     * @brief Per-channel power-of-two scale for high dynamic range trace samples.
     */
    glm::vec3 trace_scale_{1.f};
};

/**
 * @brief Resolve one normalized forward curve coordinate with one filtered read.
 * @param table Two-row curve texture.
 * @param lane Curve index from zero to three.
 * @param position Unbounded input in normalized coordinates.
 * @return Interpolated or linearly extended ordinate.
 */
[[nodiscard]] float ReadCurve(const Texture& table, unsigned lane, float position) noexcept;

/**
 * @brief Evaluate a piecewise linear curve and the extensions of its two outside segments.
 * @param points Sorted knots, or an empty list for an unmodified channel.
 * @param x Input coordinate.
 * @return Interpolated value in the original domain.
 */
[[nodiscard]] float EvaluateCurve(std::span<const glm::vec2> points, float x) noexcept;

}  // namespace XOS::Nerion::Detail

#endif
