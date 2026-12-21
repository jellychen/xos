/**
 * @file instance-placement-cache.h
 * @brief Share projected mesh placements between compatible groups of one camera traversal.
 */

#ifndef NXR_RENDER_SCENE_INSTANCE_PLACEMENT_CACHE_H
#define NXR_RENDER_SCENE_INSTANCE_PLACEMENT_CACHE_H

#include "../core/matrix.h"
#include "../renderable/mesh-instance.h"
#include "geometry-bounds.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace XOS::Nerion::Detail {

class CameraFrustum;

/**
 * @brief Retain indices of already projected geometry inside the frame's draw list.
 * @details Use only during collection for a single camera, before the draw list can be sorted.
 * The scene keeps the authored placement arrays alive for this traversal.
 */
class InstancePlacementCache final {
public:

    /**
     * @brief Half-open index range of a source group's projected draw records.
     */
    using Range = std::pair<std::size_t, std::size_t>;

    /**
     * @brief Find transforms and visibility from an earlier group with identical inputs.
     * @param placements Active source array, including its current prefix length.
     * @param world World transform of the node owning these placements.
     * @param bounds Inherited local extent, or null when culling keeps every placement.
     * @param frustum Camera testing the placements, or null when culling is disabled.
     * @return Recorded draw range. An engaged empty range means no placement was visible.
     */
    [[nodiscard]] std::optional<Range> Find(
        std::span<const MeshInstance> placements,
        const Matrix&                 world,
        const GeometryBounds*         bounds,
        const CameraFrustum*          frustum) const noexcept;

    /**
     * @brief Remember a material group's complete, preprojected placement range.
     * @param placements Stable source array whose visible prefix was recorded.
     * @param world World transform used to record the group.
     * @param bounds Inherited local extent used by culling, or null when unbounded.
     * @param frustum Camera used by culling, or null when every placement can be drawn.
     * @param draws Source range in the camera's unsorted draw list.
     */
    void Remember(
        std::span<const MeshInstance> placements,
        const Matrix&                 world,
        const GeometryBounds*         bounds,
        const CameraFrustum*          frustum,
        Range                         draws) noexcept;

private:

    /**
     * @brief Exact input key and resulting draw range for one active placement source.
     */
    struct Entry {
        /**
         * @brief Borrowed active prefix. Its address and length identify the placements and tint.
         */
        std::span<const MeshInstance> placements_;

        /**
         * @brief Exact owning transform, including scale, shear and mirrored orientation.
         */
        Matrix world_;

        /**
         * @brief Camera frustum, or null when local bounds do not affect visibility.
         */
        const CameraFrustum* frustum_{};

        /**
         * @brief Exact bits of the bound's minimum, maximum, and interior reference point.
         */
        std::array<std::uint32_t, 9> bounds_{};

        /**
         * @brief Visible source packets written in authored order with final clip matrices.
         */
        Range draws_;
    };

    /**
     * @brief Last unculled and last camera-culled group, kept separately for material changes.
     */
    std::array<std::optional<Entry>, 2> entries_;
};

}  // namespace XOS::Nerion::Detail
#endif
