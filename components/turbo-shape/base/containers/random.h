/**
 * @file random.h
 * @brief Random for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_RANDOM_H
#define TS_BASE_CONTAINERS_RANDOM_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Retrieves the random float of the geometry.
 * @return Random float.
 */
inline float RandomFloat() {
    /*
     * Generate a random float between 0 and 1.
     */
    return float(std::rand()) / float(RAND_MAX);
}

/**
 * @brief Computes the random float result for geometry.
 * @param min Min.
 * @param max Max.
 * @return Random float.
 */
inline float RandomFloat(float min, float max) {
    /*
     * Generate a random float between min and max.
     */
    return min + RandomFloat() * (max - min);
}

}

#endif
