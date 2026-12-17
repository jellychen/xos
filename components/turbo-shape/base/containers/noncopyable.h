/**
 * @file noncopyable.h
 * @brief Noncopyable for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_NONCOPYABLE_H
#define TS_BASE_CONTAINERS_NONCOPYABLE_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Noncopyable for geometry.
 */
class Noncopyable {
public:

    /**
     * @brief Initializes the noncopyable with its default state.
     */
    Noncopyable() = default;

    /**
     * @brief Initializes the noncopyable with its default state.
     */
    Noncopyable(const Noncopyable&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    Noncopyable& operator=(const Noncopyable&) = delete;
};

}

#endif
