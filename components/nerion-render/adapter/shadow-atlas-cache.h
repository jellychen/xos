/**
 * @file shadow-atlas-cache.h
 * @brief Exact depth dependencies for a backend-owned shadow atlas.
 */

#ifndef NXR_RENDER_ADAPTER_SHADOW_ATLAS_CACHE_H
#define NXR_RENDER_ADAPTER_SHADOW_ATLAS_CACHE_H

#include "shadow-plan.h"
#include "../scene/draw-range.h"
#include "../scene/material/side.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Nerion::Detail {

struct Draw;
struct Frame;

/**
 * @brief Snapshot the inputs to one rigid triangle caster's depth draw.
 */
struct ShadowCasterDepth {
    /**
     * @brief Geometry address and owner distinguish an allocation even if an address is reused.
     * @details The atlas does not keep the geometry or its native vertex buffers alive.
     */
    const Geometry*               geometry_{};
    std::weak_ptr<const Geometry> owner_;

    /**
     * @brief Exact caster world matrix composed with each selected light projection.
     */
    Matrix model_{};

    /**
     * @brief Frozen draw interval, even if the geometry's authored range has since been edited.
     */
    DrawRange range_;

    /**
     * @brief Face policy and atlas tiles used by the depth draw.
     */
    MaterialSide         side_{};
    ShadowPlan::FaceMask faces_{};
};

/**
 * @brief Track the raster inputs of the latest rigid opaque shadow atlas.
 * @details Keep one cache per native atlas. Call MatchOrRemember() immediately before its depth
 * pass. Honor a hit only while the matching pixels are available on this submission stream.
 * Call Invalidate() when replacing the image or abandoning its writer.
 */
class ShadowAtlasCache final {
public:

    /**
     * @brief Compare depth dependencies and remember the candidate on a cache miss.
     * @param frame Compiled frame retaining the draw packets and geometry.
     * @param plan Shadow draw range and light projections for the candidate atlas.
     * @return True when the resident depth pass can be reused. A false result needs a depth pass.
     */
    [[nodiscard]] bool MatchOrRemember(const Frame& frame, const ShadowPlan& plan);

    /**
     * @brief Match a captured forward scene without constructing a compositor frame.
     * @param draws Borrowed packets including standalone casters, indexed by the plan.
     * @param plan Candidate atlas with the same packet indices.
     * @return True when the resident atlas can be sampled without another depth pass.
     */
    [[nodiscard]] bool MatchOrRemember(std::span<const Draw> draws, const ShadowPlan& plan);

    /**
     * @brief Drop the previous candidate and release its weak geometry references.
     */
    void Invalidate() noexcept;

private:

    /**
     * @brief Only the populated light matrices affect rasterization. Sampling controls may change.
     */
    std::array<Matrix, ShadowUniforms::capacity_> transforms_{};

    /**
     * @brief Raster viewport gutters and their populated faces for the last cascaded atlas.
     */
    std::array<float, ShadowUniforms::capacity_> insets_{};
    ShadowPlan::FaceMask                         cascade_faces_{};

    /**
     * @brief Last depth draws, in their recorded order after light-face culling.
     */
    std::vector<ShadowCasterDepth> casters_;

    /**
     * @brief Last tile size and active projection count. Zero faces marks an invalid atlas.
     */
    int      tile_size_{};
    unsigned faces_{};
};

}  // namespace XOS::Nerion::Detail
#endif
