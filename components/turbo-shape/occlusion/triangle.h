/**
 * @file triangle.h
 * @brief Local triangle payloads in traversal order.
 */

#ifndef TS_OCCLUSION_TRIANGLE_H
#define TS_OCCLUSION_TRIANGLE_H

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Preserves exact input corners so adjacent faces share identical edge endpoints.
 */
struct OcclusionTriangle {
    /**
     * @brief First model-space corner, the origin of both edges used for the normal.
     */
    glm::vec3 a_;

    /**
     * @brief Second model-space corner in the winding order supplied by the caller.
     */
    glm::vec3 b_;

    /**
     * @brief Third model-space corner, retained exactly for shared-edge ray tests.
     */
    glm::vec3 c_;
};

}

#endif
