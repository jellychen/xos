/**
 * @file triplanar-mapping.cc
 * @brief Triplanar mapping for geometry primitives.
 */

#include "triplanar-mapping.h"

namespace XOS::TS::Math3D {

/**
 * @brief Computes the planar mapping result for geometry.
 * @param pos Pos.
 * @param axis Axis used for the operation.
 * @return Planar mapping.
 */
glm::vec2 PlanarMapping(const glm::vec3& pos, int axis) {
    switch (axis) {
    /*
     * Projection to YZ plane.
     */
    case 0: return glm::vec2(pos.y, pos.z);

    /*
     * Projection to XZ plane.
     */
    case 1: return glm::vec2(pos.x, pos.z);

    /*
     * Projection to XY plane.
     */
    default: return glm::vec2(pos.x, pos.y);
    }
}

/**
 * @brief Computes the triplanar blend weights result for geometry.
 * @param normal Normal direction in model space.
 * @return Triplanar blend weights.
 */
glm::vec3 TriplanarBlendWeights(const glm::vec3& normal) {
    return glm::abs(normal) / (glm::abs(normal.x) + glm::abs(normal.y) + glm::abs(normal.z));
}

/**
 * @brief Computes the calc result for geometry.
 * @param position Position in model coordinates.
 * @param normal Normal direction in model space.
 * @return Computed vec2.
 */
glm::vec2 TriplanarMapping::Calc(const glm::vec3& position, const glm::vec3& normal) {
    const glm::vec3 weights = TriplanarBlendWeights(normal);
    glm::vec2       uvX     = PlanarMapping(position, 0);
    glm::vec2       uvY     = PlanarMapping(position, 1);
    glm::vec2       uvZ     = PlanarMapping(position, 2);
    uvX *= weights.x;
    uvY *= weights.y;
    uvZ *= weights.z;
    return uvX + uvY + uvZ;
}

}
