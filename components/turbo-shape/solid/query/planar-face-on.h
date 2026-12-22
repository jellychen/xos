/**
 * @file planar-face-on.h
 * @brief Associates a projected planar region with its source face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PLANAR_FACE_ON_H
#define TS_SOLID_QUERY_PLANAR_FACE_ON_H

#include "solid/construct/region.h"

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief One planar face in the requested frame.
 */
struct PlanarFaceOn {
    /**
     * @brief Face index in the source body.
     */
    std::size_t face_;

    /**
     * @brief Outward unit normal in world coordinates.
     */
    glm::dvec3 outward_;

    /**
     * @brief Filled regions with counterclockwise outer loops.
     */
    std::vector<Region> regions_;
};

}

#endif
