/**
 * @file vertex-frame.cc
 * @brief Display the authored normal and tangent streams of a mesh.
 */

#include "vertex-normals.h"
#include "vertex-tangents.h"
#include "segments.h"

#include <glm/geometric.hpp>

namespace XOS::Nerion {
namespace {

/**
 * @brief Build one segment per valid base vertex direction.
 * @param helper Destination published only after all endpoints are valid.
 * @param mesh Weak source resolved by the caller.
 * @param size World length of each displayed direction.
 * @param normals Select inverse transpose for normals, forward transform for tangents.
 */
void ShowDirections(
    Line&                              helper,
    const std::shared_ptr<const Mesh>& mesh,
    float                              size,
    bool                               normals) {
    Detail::Segments edges;
    if (mesh) {
        const auto      world = Detail::WorldTransform(*mesh);
        const glm::mat3 linear{world};
        if (normals && glm::determinant(linear) == 0) {
            throw std::invalid_argument("Vertex normals require an invertible mesh transform");
        }
        const auto basis = normals ? glm::inverseTranspose(linear) : linear;
        /*
         * A zero authored normal requests flat shading. Skip absent attributes
         * instead of normalizing a zero vector into invalid vertex data.
         */
        for (const auto& vertex : mesh->GetGeometry()->Vertices()) {
            const auto axis =
                basis * Detail::HelperVector(normals ? vertex.normal_ : vertex.tangent_);
            if (glm::dot(axis, axis) > 0) {
                const glm::vec3 origin{
                    world * glm::vec4{Detail::HelperVector(vertex.position_), 1}
                };
                edges.Add(origin, origin + size * glm::normalize(axis));
            }
        }
    }
    helper.SetGeometry(edges.Build(helper.Parent()));
}

}  // namespace

/**
 * @brief Show the current base vertex normals.
 * @param mesh Source geometry and transform.
 * @param size Segment extent.
 * @param color Linear line tint.
 */
VertexNormalsHelper::VertexNormalsHelper(
    const std::shared_ptr<const Mesh>& mesh,
    float                              size,
    Color                              color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      mesh_(mesh),
      size_(Detail::HelperExtent(size)) {
    material_.color_ = color;
    Update();
}

/**
 * @brief Refresh the displayed normals, clearing expired sources.
 */
void VertexNormalsHelper::Update() {
    ShowDirections(*this, mesh_.lock(), size_, true);
}

/**
 * @brief Show the current base vertex tangents.
 * @param mesh Source geometry and transform.
 * @param size Segment extent.
 * @param color Linear line tint.
 */
VertexTangentsHelper::VertexTangentsHelper(
    const std::shared_ptr<const Mesh>& mesh,
    float                              size,
    Color                              color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      mesh_(mesh),
      size_(Detail::HelperExtent(size)) {
    material_.color_ = color;
    Update();
}

/**
 * @brief Refresh the displayed tangents, clearing expired sources.
 */
void VertexTangentsHelper::Update() {
    ShowDirections(*this, mesh_.lock(), size_, false);
}

}  // namespace XOS::Nerion
