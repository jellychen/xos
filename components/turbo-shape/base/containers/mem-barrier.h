/**
 * @file mem-barrier.h
 * @brief Mem barrier for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_MEM_BARRIER_H
#define TS_BASE_CONTAINERS_MEM_BARRIER_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Mem barrier for geometry.
 */
class MemBarrier final {
public:

    /**
     * @brief Reads the current value.
     */
    static void Load();

    /**
     * @brief Publishes the supplied value.
     */
    static void Store();
};

}

#endif
