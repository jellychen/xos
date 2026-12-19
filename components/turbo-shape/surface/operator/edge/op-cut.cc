/**
 * @file op-cut.cc
 * @brief Preserves the original plane operator while sharing validated face cutting.
 */

#include "op.h"

#include "surface/operator/face/knife.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Inserts an infinite plane section without removing either side.
 * @param plane Plane in normal and signed-offset form.
 * @return True only if the complete checked section is published.
 */
bool OP::Cut(const Math3D::Plane& plane) {
    const glm::dvec3 normal(plane.GetNormal());
    const double     square = glm::dot(normal, normal);
    if (!mesh_ || !std::isfinite(plane.GetDistance()) || !std::isfinite(square) || !(square > 0)) {
        return false;
    }
    return FaceOps::Knife::Bisect(*mesh_, normal * (plane.GetDistance() / square), normal);
}

}
