/**
 * @file face-sample.h
 * @brief Describes local surface measurements oriented by the shell.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_SAMPLE_H
#define TS_SOLID_QUERY_FACE_SAMPLE_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Regular point on a face's native support.
 */
struct FaceSample {
    /**
     * @brief Model coordinates and outward unit normal.
     */
    glm::dvec3 point_, normal_;

    /**
     * @brief Model area per unit area in parameter space.
     */
    double jacobian_;
};

}

#endif
