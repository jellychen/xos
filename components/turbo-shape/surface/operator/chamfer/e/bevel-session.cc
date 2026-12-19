/**
 * @file bevel-session.cc
 * @brief Bevel session for halfedge mesh.
 */

#include "bevel-session.h"

#include "patch-builder.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E {

namespace {

/**
 * @brief Tests whether the chamfer editing is valid affine transform.
 * @param matrix Transformation matrix.
 * @return True when the input is valid affine transform.
 */
bool IsValidAffineTransform(const glm::mat4& matrix) {
    for (size_t column = 0; column < 4; ++column) {
        for (size_t row = 0; row < 4; ++row) {
            if (!std::isfinite(matrix[column][row])) {
                return false;
            }
        }
    }

    /*
     * Epsilon.
     */
    constexpr float kEpsilon = 1e-8f;
    return std::abs(matrix[0][3]) <= kEpsilon && std::abs(matrix[1][3]) <= kEpsilon &&
           std::abs(matrix[2][3]) <= kEpsilon && std::abs(matrix[3][3] - 1.0f) <= kEpsilon &&
           std::abs(glm::determinant(matrix)) > kEpsilon;
}

}

/**
 * @brief Executes the requested operation.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @param options Settings for this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> BevelSession::Run(
    const Mesh*           mesh,
    std::span<const Edge> selectedEdges,
    const BevelOptions*   options) const {
    if (nullptr == mesh || nullptr == options || selectedEdges.empty()) {
        return nullptr;
    }
    if (options->width_ <= 0.0f || !std::isfinite(options->width_) ||
        options->segments_count_ < 1 || options->segments_count_ > 128) {
        return nullptr;
    }

    if (mesh->IsEmpty()) {
        return nullptr;
    }
    if (!IsValidAffineTransform(options->object_world_)) {
        return nullptr;
    }

    PatchBuilder builder;
    return builder.Build(
        mesh,
        selectedEdges,
        options->width_,
        options->segments_count_,
        options->clamp_overlap_,
        &options->object_world_,
        options);
}

}
