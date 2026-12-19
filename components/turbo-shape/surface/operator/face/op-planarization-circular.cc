/**
 * @file op-planarization-circular.cc
 * @brief Op planarization circular for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/vertex-motion.h"

#include "base/math/spatial/plane.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the planarization circular operation to the current selection.
 * @param face Face to process.
 * @return True if the requested operation succeeds.
 */
bool OP::PlanarizationCircular(const Face face) {
    if (!mesh_ || !mesh_->Available(face)) {
        return false;
    }

    /*
     * Project every original corner before writing any positions. Keeping the mean
     * projected radius preserves the scale of the selection while making it circular.
     */
    const auto center = CalcCenter(face);
    const auto normal = CalcNormal(face);
    if (!(glm::length(normal) > 0)) {
        return false;
    }

    const Math3D::Plane                       plane(normal, center);
    std::vector<std::pair<Vertex, glm::vec3>> directions;
    directions.reserve(mesh_->Valence(face));
    double sum = 0;
    for (const auto vertex : mesh_->Vertices(face)) {
        const auto  p        = ToGLM(mesh_->GetPosition(vertex));
        const auto  delta    = plane.ProjectionPoint(p) - center;
        const float distance = glm::length(delta);
        if (!(distance > 0) || !std::isfinite(distance)) {
            return false;
        }
        sum += distance;
        directions.emplace_back(vertex, delta / distance);
    }

    Surface::Detail::VertexMotion motion(*mesh_);
    motion.Reserve(directions.size());
    const float radius = static_cast<float>(sum / directions.size());
    for (const auto& [vertex, direction] : directions) {
        const auto point = center + direction * radius;
        motion.Set(vertex, Point(point.x, point.y, point.z));
    }
    return static_cast<bool>(motion.Apply());
}

}
