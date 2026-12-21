/**
 * @file face-hit.h
 * @brief Describes a face meeting in model space.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_HIT_H
#define TS_SOLID_QUERY_FACE_HIT_H

#include <cstddef>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One exact face meeting on a body snapshot.
 */
struct FaceHit {
    /**
     * @brief Distance from the query origin, face index and position in model units.
     */
    double      distance_;
    std::size_t face_;
    glm::dvec3  point_;
};

}

#endif
