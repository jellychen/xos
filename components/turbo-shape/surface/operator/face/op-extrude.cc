/**
 * @file op-extrude.cc
 * @brief Records one extrusion direction per connected component and one track per cap vertex.
 */

#include "op.h"

#include "offset-region.h"
#include "op-extrude-context.h"
#include "base/math/spatial/accumulate-normal.h"
#include "surface/algorithms/normals.h"
#include "surface/operator/selection-marks.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Lifts an edge-connected selection, retaining all internal faces and edges.
 * @param cluster Validated region with one or more closed contours.
 * @param context Destination for absolute uniform and per-vertex tracks.
 * @return True after connecting the sides and capturing every unique cap point.
 */
bool OP::BuildOffset(const MeshConnectedFacesCluster& cluster, OPExtrudeContext& context) {
    /*
     * Fit a common direction to the original region before inserting any walls.
     * A closed band can have cancelling normals, so keep its local directions.
     */
    Math3D::AccumulateNormal normals;
    normals.Begin();
    for (auto face : cluster.Faces()) {
        normals.Put(ToGLM(FaceNormal(*mesh_, face)));
    }
    normals.End();
    const auto uniform = CorrectNormal(normals.Data());
    const auto gain    = [&](glm::vec3 direction) {
        const float length = glm::length(glm::vec3(matrix_ * glm::vec4(direction, 0.0f)));
        return length > 0 ? 1.0f / length : 0.0f;
    };
    const auto uniformGain = gain(uniform);
    const auto rim         = Detail::ConnectRegion(*mesh_, cluster, false);
    if (rim.empty()) {
        return false;
    }

    /*
     * Include interior vertices exactly once. A displaced cap remains joined
     * across selected edges, including a shared center in a grid of quads.
     */
    Surface::Detail::SelectionMarks seen;
    if (context.vs_.empty()) {
        context.vs_.reserve(rim.size());
    }
    for (auto face : cluster.Faces()) {
        for (auto v : mesh_->Vertices(face)) {
            if (!seen.Insert(v.Index())) {
                continue;
            }
            const auto direction   = CorrectNormal(ToGLM(VertexNormal(*mesh_, v)));
            auto&      item        = context.vs_.emplace_back();
            item.vertex_           = v;
            item.start_position_   = ToGLM(mesh_->GetPosition(v));
            item.dir_              = direction;
            item.dir_gain_         = gain(direction);
            item.dir_uniform_      = uniformGain > 0 ? uniform : direction;
            item.dir_uniform_gain_ = uniformGain > 0 ? uniformGain : item.dir_gain_;
        }
    }
    return true;
}

}
