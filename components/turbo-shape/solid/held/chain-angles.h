/**
 * @file chain-angles.h
 * @brief Specifies continuation and smoothness thresholds for retained edge chains.
 * @details Adapted from SolidCraft kernel-api. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CHAIN_ANGLES_H
#define TS_SOLID_HELD_CHAIN_ANGLES_H

#include <numbers>

namespace XOS::TS::Solid {

/**
 * @brief Tangent-chain thresholds in radians, strictly between zero and pi/2.
 */
struct ChainAngles {
    /**
     * @brief Maximum turn between two consecutive spatial curves.
     */
    double join_ = std::numbers::pi / 360.;

    /**
     * @brief Maximum angle between adjacent surface normals at a smooth join.
     */
    double smooth_ = std::numbers::pi / 360.;

    /**
     * @brief Stop where a crease between two curved supports closes.
     */
    bool stop_where_creases_close_ = false;
};

}

#endif
