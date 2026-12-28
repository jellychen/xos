/**
 * @file parameter.h
 * @brief Stores a rounded parameter together with its certified range.
 */

#ifndef TS_SOLID_SKETCH_HATCH_PARAMETER_H
#define TS_SOLID_SKETCH_HATCH_PARAMETER_H

#include "bound.h"

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief A measured contact or an exactly accumulated phase on one member.
 */
struct Parameter {
    /**
     * @brief Enclosure used for ordering and overlap tests.
     */
    Bound range_;

    /**
     * @brief Representative coordinate used to emit marks.
     */
    double value_;
};

}

#endif
