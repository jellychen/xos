/**
 * @file op-transform.cc
 * @brief Computes checked affine and projective edits on independent surface pages.
 */

#include "op.h"

#include "position-edit.h"

#include <limits>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Maps a manifold surface without crossing the projective horizon.
 * @param matrix Homogeneous transformation in model coordinates.
 * @return False without publishing a singular, nonfinite or collapsed result.
 */
bool OP::Transform(const glm::mat4& matrix) {
    const double determinant = glm::determinant(glm::dmat4(matrix));
    if (!mesh_ || !std::isfinite(determinant) || determinant == 0) {
        return false;
    }
    if (!mesh_->VerticesCount()) {
        return true;
    }

    /*
     * Equal signs at the endpoints guarantee a finite image along each edge.
     * Reject the complete edit if any vertex crosses the initial half-space.
     */
    const auto first     = *mesh_->Vertices().begin();
    const auto reference = (matrix * glm::vec4(ToGLM(mesh_->GetPosition(first)), 1)).w;
    const auto transform = [&](Vertex, const glm::vec3& point) {
        const auto mapped = matrix * glm::vec4(point, 1);
        if (mapped.w == 0 || !std::isfinite(mapped.w) || (mapped.w < 0) != (reference < 0)) {
            return glm::vec3(std::numeric_limits<float>::quiet_NaN());
        }
        return glm::vec3(mapped) / mapped.w;
    };
    if (determinant > 0) {
        return mesh_->MapPositions(transform);
    }
    Mesh reflected(*mesh_);
    return reflected.MapPositions(transform) && CommitReflection(reflected);
}

}
