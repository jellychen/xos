/**
 * @file intersection-group.h
 * @brief Source face selections for one connected region of illegal contact.
 */

#ifndef TS_SURFACE_DOCTOR_INTERSECTION_GROUP_H
#define TS_SURFACE_DOCTOR_INTERSECTION_GROUP_H

#include "surface/face.h"

#include <array>
#include <vector>

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Stores original face handles sorted by slot. A face may occur in more than one region.
 */
struct IntersectionGroup {
    /**
     * @brief Unique source faces for selecting or highlighting this region.
     */
    std::vector<Face> faces_;

    /**
     * @brief Unique intersecting face pairs. Two equal handles identify a face crossing itself.
     */
    std::vector<std::array<Face, 2>> pairs_;
};

}

#endif
