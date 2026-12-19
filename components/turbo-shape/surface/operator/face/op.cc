/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/selection-normal.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Initializes the face editing operation from the supplied parameters.
 * @param mesh Shared mesh handle passed by reference.
 * @param matrix Transformation matrix.
 * @throws std::invalid_argument Nullptr == mesh_.
 */
OP::OP(std::shared_ptr<Mesh>& mesh, const glm::mat4& matrix) : mesh_(mesh), matrix_(matrix) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("nullptr == mesh_");
    }
    matrix_inverse_ = glm::inverse(matrix_);
}

/**
 * @brief Applies the correct normal operation to the current selection.
 * @param normal Normal direction in model space.
 * @return Correct normal.
 */
glm::vec3 OP::CorrectNormal(const glm::vec3& normal) {
    glm::mat3 normalMatrix = glm::transpose(glm::mat3(matrix_inverse_));
    glm::vec3 n            = Surface::Detail::SelectionNormal(normalMatrix * normal);
    return Surface::Detail::SelectionNormal(glm::vec3(matrix_inverse_ * glm::vec4(n, 0.0f)));
}

}
