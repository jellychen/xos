/**
 * @file patch-builder.h
 * @brief Patch builder for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_PATCH_BUILDER_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_PATCH_BUILDER_H

#include "topology-snapshot.h"
#include "op.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Patch builder for chamfer editing.
 */
class PatchBuilder final {
public:

    /**
     * @brief Builds the patch builder from the current inputs.
     * @param mesh Surface mesh borrowed for the operation.
     * @param selectedEdges Edges selected for the edit.
     * @param width Width in model units.
     * @param segmentsCount Number of segments along the generated profile.
     * @param clampOverlap Flag controlling clamp overlap.
     * @param objectWorld Object world.
     * @param style Optional profile, rail and material settings, borrowed through the call.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<Mesh> Build(
        const Mesh*           mesh,
        std::span<const Edge> selectedEdges,
        float                 width,
        size_t                segmentsCount,
        bool                  clampOverlap,
        const glm::mat4*      objectWorld,
        const BevelOptions*   style = nullptr);
};

}

#endif
