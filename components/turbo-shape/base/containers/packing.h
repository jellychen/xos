/**
 * @file packing.h
 * @brief Packing for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_PACKING_H
#define TS_BASE_CONTAINERS_PACKING_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Packing for geometry.
 */
class Packing {
public:

    /**
     * @brief Computes the rgba2Depth result for geometry.
     * @param r Radius or right operand.
     * @param g Uint8 t used for this operation.
     * @param b Second operand.
     * @param a First operand.
     * @return Rgba2Depth.
     */
    static float RGBA2Depth(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
};

}

#endif
