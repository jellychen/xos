/**
 * @file noncopyable-nonheap.h
 * @brief Noncopyable nonheap for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_NONCOPYABLE_NONHEAP_H
#define TS_BASE_CONTAINERS_NONCOPYABLE_NONHEAP_H

#include "base/require.h"
#include "nonheap.h"
#include "noncopyable.h"

namespace XOS::TS::Base {

/**
 * @brief Noncopyable nonheap for geometry.
 */
class NoncopyableNonheap : public Nonheap, public Noncopyable {
public:

    /**
     * @brief Initializes the noncopyable nonheap with its default state.
     */
    NoncopyableNonheap() = default;
};

}

#endif
