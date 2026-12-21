/**
 * @file material-sides.h
 * @brief Describes local material occupancy along an oriented normal.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_MATERIAL_SIDES_H
#define TS_SOLID_QUERY_MATERIAL_SIDES_H

namespace XOS::TS::Solid {

/**
 * @brief Occupancy immediately to either side of a sample.
 */
struct MaterialSides {
    /**
     * @brief Material along the reversed and forward probe directions.
     */
    bool negative_, positive_;
};

}

#endif
