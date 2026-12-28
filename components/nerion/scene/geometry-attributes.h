/**
 * @file geometry-attributes.h
 * @brief Attribute storage shared by a geometry and the frames that have recorded it.
 */

#ifndef NXR_SCENE_GEOMETRY_ATTRIBUTES_H
#define NXR_SCENE_GEOMETRY_ATTRIBUTES_H

#include "geometry-bounds.h"
#include "morph-target.h"
#include "morph-weights.h"
#include "skin-vertex.h"
#include "triangle-layout.h"
#include "vertex.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain one version of the editable streams and the metadata derived from them.
 * @details Geometry populates this storage before publication. Draws share it until their
 * buffers are retired. An edit publishes a different allocation.
 */
struct GeometryAttributes {
    /**
     * @brief Interleaved positions, surface frame and primary UV coordinates.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Native draw indices, with the closing entry added for line loops.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Fixed triangles replace the owned index stream for deforming revisions.
     */
    std::shared_ptr<const TriangleLayout> layout_;

    /**
     * @brief Joint influences in vertex order and the minimum required palette length.
     */
    std::vector<SkinVertex> skin_;
    unsigned                required_joint_count_{};

    /**
     * @brief Local extent of the positively weighted vertices for each palette entry.
     */
    std::vector<std::optional<GeometryBounds>> skin_joint_bounds_;

    /**
     * @brief Canonical relative morph streams and their position deltas' bounds.
     */
    std::vector<MorphTarget>                   morph_targets_;
    std::vector<std::optional<GeometryBounds>> morph_position_bounds_;

    /**
     * @brief Record which targets, and which color streams, were authored as absolute values.
     */
    std::bitset<MorphWeights::capacity_> absolute_morph_colors_;
    std::bitset<MorphWeights::capacity_> absolute_morph_targets_;

    /**
     * @brief Optional UV1 through UV3 values and linear RGBA multipliers in vertex order.
     */
    std::vector<std::array<Vec2, 3>> secondary_uvs_;
    std::vector<Color>               colors_;
};

}  // namespace XOS::Nerion::Detail
#endif
