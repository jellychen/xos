/**
 * @file shadow-plan.h
 * @brief Per-view shadow atlas geometry and immutable caster indices.
 */

#ifndef NXR_ADAPTER_SHADOW_PLAN_H
#define NXR_ADAPTER_SHADOW_PLAN_H

#include "pixel-rect.h"
#include "shadow-uniforms.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Render faces and casters into an atlas immediately before drawing the view.
 */
struct ShadowPlan {
    /**
     * @brief Number of shadow faces allowed on a single atlas row.
     */
    static constexpr unsigned max_columns_ = 5;

    /**
     * @brief Constant block shared by all lit draws in the view.
     */
    ShadowUniforms uniforms_{};

    /**
     * @brief Width and height of each directional, spot or point face, in pixels.
     */
    int tile_size_{512};

    /**
     * @brief Absolute indices into the frame's sorted draw list.
     */
    std::vector<std::size_t> casters_;

    /**
     * @brief Number of sequential atlas faces used by the shadow-casting lights.
     */
    unsigned faces_{};

    /**
     * @brief Calculate the tightly packed atlas dimensions for a nonempty plan.
     */
    [[nodiscard]] PixelSize Extent() const noexcept {
        const auto columns = std::min(faces_, max_columns_);
        const auto rows    = (faces_ + columns - 1) / columns;
        return {static_cast<int>(columns) * tile_size_, static_cast<int>(rows) * tile_size_};
    }

    /**
     * @brief Return the tile viewport in native texture coordinates.
     * @param face Index in the populated prefix of the transform block.
     */
    [[nodiscard]] PixelRect Tile(unsigned face) const noexcept {
        const auto columns = std::min(faces_, max_columns_);
        return {
            static_cast<int>(face % columns) * tile_size_,
            static_cast<int>(face / columns) * tile_size_,
            tile_size_,
            tile_size_};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
