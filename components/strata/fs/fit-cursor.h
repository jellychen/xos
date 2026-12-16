/**
 * @file fit-cursor.h
 * @brief Transaction-local lower bound for repeated best-fit allocation.
 */

#ifndef STRATA_FS_FIT_CURSOR_H
#define STRATA_FS_FIT_CURSOR_H

#include "database/record.h"

namespace XOS::Strata::Detail {

/**
 * @brief A proof that no available extent precedes the hint for this exact request.
 * @details Deletions preserve this bound. An insertion can lower it. Every hit still
 * seeks the live index, so an already consumed extent can never be returned twice.
 */
struct FitCursor {
    /**
     * @brief Requested byte length. Zero marks an unused or invalidated slot.
     */
    Number request_ = 0;

    /**
     * @brief Inclusive lower bound in the length and physical offset order.
     */
    Number length_ = 0, offset_ = 0;

    /**
     * @brief Account for a newly available extent, including the tail of a split.
     * @param start First available byte.
     * @param size Length of the new extent.
     */
    void Offer(Number start, Number size) noexcept {
        if (request_ && size >= request_ &&
            (size < length_ || (size == length_ && start < offset_))) {
            length_ = size;
            offset_ = start;
        }
    }
};

}

#endif
