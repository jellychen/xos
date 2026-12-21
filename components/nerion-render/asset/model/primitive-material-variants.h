/**
 * @file primitive-material-variants.h
 * @brief Share a primitive's authored material alternatives across its imported nodes.
 */

#ifndef NXR_RENDER_ASSET_MODEL_PRIMITIVE_MATERIAL_VARIANTS_H
#define NXR_RENDER_ASSET_MODEL_PRIMITIVE_MATERIAL_VARIANTS_H

#include "../../renderable/points-material.h"
#include "../../scene/material/surface.h"

#include <utility>
#include <variant>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Final material values for one imported primitive and its draw topology.
 * @details Every material in a table has the same alternative type. A loader fills the table
 * once and binds the immutable result to every occurrence of the source primitive.
 */
struct PrimitiveMaterialVariants {
    /**
     * @brief Triangle, line, or point material, respectively.
     */
    using Material = std::variant<MeshMaterial, MeshBasicMaterial, PointsMaterial>;

    /**
     * @brief Material specified by the primitive outside the variants extension.
     */
    Material original_;

    /**
     * @brief Alternative materials indexed by strictly increasing asset-level variant index.
     */
    std::vector<std::pair<std::size_t, Material>> alternatives_;
};

}  // namespace XOS::Nerion::Detail
#endif
