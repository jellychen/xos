/**
 * @file triplanar-mapping.h
 * @brief Triplanar mapping for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_TRIPLANAR_MAPPING_H
#define TS_BASE_MATH_SPATIAL_TRIPLANAR_MAPPING_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Triplanar mapping for geometry.
 */
class TriplanarMapping final {
public:

    /**
     * @brief Computes the calc result for geometry.
     * @param position Position in model coordinates.
     * @param normal Normal direction in model space.
     * @return Computed vec2.
     */
    static glm::vec2 Calc(const glm::vec3& position, const glm::vec3& normal);
};

}

#endif
