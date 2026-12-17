/**
 * @file allocation-exception.h
 * @brief Reports allocation failures during surface operations.
 */

#ifndef TS_SURFACE_ALLOCATION_EXCEPTION_H
#define TS_SURFACE_ALLOCATION_EXCEPTION_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Allocation exception for halfedge connectivity.
 */
class AllocationException : public std::length_error {
public:

    /**
     * @brief Initializes the allocation exception from the supplied parameters.
     * @param what What.
     */
    AllocationException(const std::string& what) : std::length_error(what) {
    }
};
}

#endif
