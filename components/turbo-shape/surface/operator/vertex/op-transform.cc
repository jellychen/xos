/**
 * @file op-transform.cc
 * @brief Applies projective edits to absolute vertex positions.
 */

#include "op.h"

#include "surface/operator/deformation/op.h"

#include <cmath>
#include <memory>

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Transforms all vertices and reverses winding for reflections.
 * @param matrix Finite nonsingular projective transformation.
 * @return True if the coordinates were transformed.
 */
bool OP::Transform(const glm::mat4& matrix) {
    return mesh_ && DeformationOps::OP(mesh_).Transform(matrix);
}

/**
 * @brief Transforms a selection from immutable input coordinates, including repeated handles.
 * @param vertices Selected handles borrowed for this call.
 * @param count Number of supplied handles.
 * @param matrix Transformation in model coordinates.
 * @return False on a stale handle, projective pole or nonfinite target.
 */
bool OP::Transform(const Vertex* vertices, size_t count, const glm::mat4& matrix) {
    if (!mesh_ || !vertices || !count) {
        return false;
    }

    /*
     * Always read the source. The same corner may occur in several incident edges.
     * A sign change of w would send the intervening geometry through infinity.
     */
    Point                    local[2];
    std::unique_ptr<Point[]> buffer;
    if (count > 2) {
        buffer = std::make_unique_for_overwrite<Point[]>(count);
    }
    auto* targets = buffer ? buffer.get() : local;
    float first   = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto v = vertices[i];
        if (!mesh_->Available(v)) {
            return false;
        }
        const auto p = matrix * glm::vec4(ToGLM(mesh_->GetPosition(v)), 1);
        if (!std::isfinite(p.w) || p.w == 0 || (i && (first < 0) != (p.w < 0))) {
            return false;
        }
        first        = p.w;
        const auto q = glm::vec3(p) / p.w;
        if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z)) {
            return false;
        }
        targets[i] = Point(q.x, q.y, q.z);
    }
    /*
     * A single page cannot partially detach. For a selection spanning several
     * pages, finish all required COW allocations before the first assignment.
     */
    if (count > 2 || (count == 2 && vertices[0].Index() / kSegmentCellSize !=
                                        vertices[1].Index() / kSegmentCellSize)) {
        for (size_t i = 0; i < count; ++i) {
            const auto& from = mesh_->GetPosition(vertices[i]);
            const auto& to   = targets[i];
            if (from[0] != to[0] || from[1] != to[1] || from[2] != to[2]) {
                static_cast<void>(mesh_->vpoint_(vertices[i]));
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        mesh_->vpoint_.Set(vertices[i], targets[i]);
    }
    return true;
}

}
