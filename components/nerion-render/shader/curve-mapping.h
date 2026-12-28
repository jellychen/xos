/**
 * @file curve-mapping.h
 * @brief Editable scalar, vector and color curve controls shared by immutable graph snapshots.
 */

#ifndef NXR_NERION_RENDER_SHADER_CURVE_MAPPING_H
#define NXR_NERION_RENDER_SHADER_CURVE_MAPPING_H

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::Nerion {

namespace Detail {
class CurveTable;
}

/**
 * @brief Select how both tangents of a material curve point are constructed.
 */
enum class CurveHandle : std::uint8_t {
    /**
     * @brief Aim each handle at the adjacent control point.
     */
    VECTOR,

    /**
     * @brief Smooth the incoming and outgoing directions, allowing overshoot.
     */
    AUTO,

    /**
     * @brief Flatten local extrema and limit each handle to its neighbor's height.
     */
    AUTO_CLAMPED
};

/**
 * @brief Control the values beyond a material curve's first and last knots.
 */
enum class CurveExtension : std::uint8_t {
    /**
     * @brief Continue the endpoint tangents.
     */
    EXTRAPOLATED,

    /**
     * @brief Keep the endpoint values constant.
     */
    HORIZONTAL
};

/**
 * @brief Controls and lookup cache owned only by curve nodes.
 * @details The first three lanes hold XYZ or RGB and the last holds the common RGB mapping.
 * A scalar curve uses only lane zero.
 */
struct CurveMapping {
    /**
     * @brief Ordered control polygons. An empty channel has the default identity line.
     */
    std::array<std::vector<glm::vec2>, 4> points_;

    /**
     * @brief Optional point modes. An empty channel selects vector handles throughout.
     */
    std::array<std::vector<CurveHandle>, 4> handles_;

    /**
     * @brief Shared extension policy for all channels.
     */
    CurveExtension extension_{CurveExtension::EXTRAPOLATED};

    /**
     * @brief Immutable lookup retained across publications by the single authoring thread.
     */
    mutable std::shared_ptr<const Detail::CurveTable> table_;

    /**
     * @brief Inspect the channel count including the combined RGB channel.
     * @return Four storage slots.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        return points_.size();
    }

    /**
     * @brief Borrow the points of one scalar, vector or color channel.
     * @param lane Valid channel index.
     * @return Controls valid for the lifetime of the mapping.
     */
    [[nodiscard]] const std::vector<glm::vec2>& operator[](std::size_t lane) const noexcept {
        return points_[lane];
    }

    /**
     * @brief Check whether the default channel may be bypassed.
     * @param lane Channel being lowered.
     * @return True for authored controls or an identity line with bounded ends.
     */
    [[nodiscard]] bool Maps(unsigned lane) const noexcept {
        return !points_[lane].empty() || extension_ == CurveExtension::HORIZONTAL;
    }
};

}  // namespace XOS::Nerion

#endif  // NXR_NERION_RENDER_SHADER_CURVE_MAPPING_H
