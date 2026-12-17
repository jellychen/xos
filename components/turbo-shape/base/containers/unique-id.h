/**
 * @file unique-id.h
 * @brief Unique id for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_UNIQUE_ID_H
#define TS_BASE_CONTAINERS_UNIQUE_ID_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Unique ID for geometry.
 */
class UniqueID final {
public:

    /**
     * @brief Advances the traversal to its next element.
     * @return Adjacent element in traversal order.
     */
    static uint64_t Next() {
        /*
         * Keep zero reserved as an invalid or uninitialized identifier.
         */
        uint64_t id;
        do {
            id = next_id_.fetch_add(1, std::memory_order_relaxed);
        } while (id == 0);
        return id;
    }

private:

    /**
     * @brief Next ID.
     */
    inline static std::atomic<uint64_t> next_id_{1};
};

}

#endif
