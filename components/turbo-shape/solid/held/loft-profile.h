/**
 * @file loft-profile.h
 * @brief Places a borrowed open or closed chain at one loft station.
 */

#ifndef TS_SOLID_HELD_LOFT_PROFILE_H
#define TS_SOLID_HELD_LOFT_PROFILE_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Input to one uncapped loft. No reference to the sketch survives construction.
 */
struct LoftProfile {
    /**
     * @brief Orthonormal world placement of the section.
     */
    PlaneForm plane_;

    /**
     * @brief Traversal-ordered segments starting at a corresponding landmark.
     */
    std::span<const SketchSegment> chain_;
};

}

#endif
