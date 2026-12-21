/**
 * @file shadow-plan.h
 * @brief Per-view shadow atlas geometry and immutable caster indices.
 */

#ifndef NXR_RENDER_ADAPTER_SHADOW_PLAN_H
#define NXR_RENDER_ADAPTER_SHADOW_PLAN_H

#include "pixel-rect.h"
#include "shadow-uniforms.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Render faces and casters into an atlas immediately before drawing the view.
 */
struct ShadowPlan {
    /**
     * @brief Atlas tile membership for one caster.
     */
    using FaceMask = std::uint32_t;
    static_assert(ShadowUniforms::capacity_ < std::numeric_limits<FaceMask>::digits);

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
     * @brief Visible faces in caster order. An empty vector submits each caster to every face.
     */
    std::vector<FaceMask> caster_faces_;

    /**
     * @brief Contiguous authored caster packets retained beyond the camera's draw range.
     */
    std::size_t standalone_first_{};
    std::size_t standalone_count_{};

    /**
     * @brief First clip block per caster, followed by one block per face in the frame.
     * @details An empty vector or a zero base means that the caster keeps its full silhouette.
     */
    std::vector<unsigned> clipping_;

    /**
     * @brief Find the material's depth-only clipping record for a light face.
     * @param caster Position in casters_.
     * @param face Face of the atlas being rasterized.
     */
    [[nodiscard]] unsigned Clipping(std::size_t caster, unsigned face = 0) const noexcept {
        const auto base = clipping_.empty() ? 0 : clipping_[caster];
        return base ? base + face : 0;
    }

    /**
     * @brief Number of sequential atlas faces used by the shadow-casting lights.
     */
    unsigned faces_{};

    /**
     * @brief Bits identifying the six-face groups contributed by point lights.
     */
    FaceMask point_faces_{};

    /**
     * @brief Bits identifying camera-fitted sun cascades with inset atlas viewports.
     */
    FaceMask cascade_faces_{};

    /**
     * @brief Encode every active atlas face in one mask.
     * @return Bits corresponding to the populated transform prefix.
     */
    [[nodiscard]] FaceMask AllFaces() const noexcept {
        return (FaceMask{1} << faces_) - 1;
    }

    /**
     * @brief Visit only the faces that can receive the caster's geometry.
     * @param caster Position in casters_.
     * @param visit Callable taking the face and whether this is the caster's first submitted face.
     */
    void ForEachCasterFace(std::size_t caster, const auto& visit) const {
        auto faces = caster_faces_.empty() ? AllFaces() : caster_faces_[caster];
        bool first = true;
        // Ascending bit order preserves the atlas face order used by clipping and shadow sampling.
        while (faces) {
            visit(static_cast<unsigned>(std::countr_zero(faces)), first);
            faces &= faces - 1;
            first = false;
        }
    }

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
        const auto inset   = static_cast<int>(uniforms_.cascades_[face].w);
        return {
            static_cast<int>(face % columns) * tile_size_ + inset,
            static_cast<int>(face / columns) * tile_size_ + inset,
            tile_size_ - 2 * inset,
            tile_size_ - 2 * inset};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
