/**
 * @file geometry-fields.cc
 * @brief Determine mesh attribute demand from the live SVM program layout.
 */

#include "geometry-fields.h"
#include "compiled-graph.h"
#include "../scene/geometry.h"
#include "../scene/material/surface.h"
#include "closure-set.h"
#include "view-response.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Select an active mesh color without baking its name into the shader layout.
 * @param material Submitted material with its source graph.
 * @param geometry Geometry snapshot holding the original vertex stream.
 * @return Zero for automatic tint, one for missing data, or two plus a matching slot.
 */
unsigned VertexColorBinding(const MeshMaterial& material, const Geometry& geometry) noexcept {
    const auto& graph = material.shader_program_;
    if (!graph) {
        return 0;
    }
    const auto name = geometry.ColorLayerName();
    if (name.empty()) {
        return 1;
    }
    const auto& layers = graph->color_layers_;
    const auto  match  = std::ranges::find(layers, name);
    return match == layers.end() ? 2u : 3u + static_cast<unsigned>(match - layers.begin());
}

/**
 * @brief Collect the geometric inputs of a material and its reachable closures.
 * @param material Standard material parameters, or null for a non-graph draw.
 * @return Union of the field masks in all channel and weight programs.
 */
unsigned GeometryFields(const MeshStandardParameters* material) noexcept {
    unsigned   fields   = 0;
    const auto channels = [&](const MeshStandardParameters* surface) {
        if (surface && surface->view_response_) {
            if (const auto& normal = surface->view_response_->normal_program_) {
                fields |= normal->GeometryFields();
            }
            for (const auto& program : surface->view_response_->programs_) {
                if (program) {
                    fields |= program->GeometryFields();
                }
            }
        }
    };
    channels(material);
    if (material && material->closures_) {
        /*
         * Compiled closure sets are flat. A weight and the two leaves
         * it selects can depend on disjoint attributes at the same hit.
         */
        for (const auto& leaf : material->closures_->leaves_) {
            if (leaf.program_) {
                fields |= leaf.program_->GeometryFields();
            }
            channels(leaf.material_.Standard());
        }
    }
    return fields;
}

}  // namespace XOS::Nerion::Detail
