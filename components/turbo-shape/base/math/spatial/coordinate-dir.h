/**
 * @file coordinate-dir.h
 * @brief Coordinate dir for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_COORDINATE_DIR_H
#define TS_BASE_MATH_SPATIAL_COORDINATE_DIR_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Selects the coordinate dir used for geometry.
 */
enum class CoordinateDir {
    /**
     * @brief Positive X direction.
     */
    PX,

    /**
     * @brief Negative X direction.
     */
    NX,

    /**
     * @brief Positive Y axis.
     */
    PY,

    /**
     * @brief Negative Y axis.
     */
    NY,

    /**
     * @brief Positive Z axis.
     */
    PZ,

    /**
     * @brief Negative Z axis.
     */
    NZ,
};

/**
 * @brief Converts the selected axis and sign into a unit vector.
 * @param dir Direction vector.
 * @return Signed coordinate basis vector.
 * @throws std::invalid_argument Invalid coordinate direction.
 */
inline glm::vec3 DirVector(const CoordinateDir dir) {
    switch (dir) {
    /*
     * Positive X direction.
     */
    case CoordinateDir::PX: return glm::vec3(+1, 0, 0);

    /*
     * Positive Y direction.
     */
    case CoordinateDir::PY: return glm::vec3(0, +1, 0);

    /*
     * Positive Z direction.
     */
    case CoordinateDir::PZ: return glm::vec3(0, 0, +1);

    /*
     * Negative X direction.
     */
    case CoordinateDir::NX: return glm::vec3(-1, 0, 0);

    /*
     * Negative Y direction.
     */
    case CoordinateDir::NY: return glm::vec3(0, -1, 0);

    /*
     * Negative Z direction.
     */
    case CoordinateDir::NZ: return glm::vec3(0, 0, -1);
    }

    throw std::invalid_argument("Invalid coordinate direction");
}

}

#endif
