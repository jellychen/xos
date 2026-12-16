/**
 * @file cached-frame.h
 * @brief Verified small live file stored in its independent compressed representation.
 */

#ifndef STRATA_FS_CACHED_FRAME_H
#define STRATA_FS_CACHED_FRAME_H

#include "database/record.h"
#include "version.h"

namespace XOS::Strata::Detail {

/**
 * @brief Keep the live revision and its verified frame under the same cache lifetime.
 */
struct CachedFrame {
    /**
     * @brief Committed metadata for the same path and payload.
     */
    Version head_;

    /**
     * @brief Complete encoded page without delta, encryption or a zero suffix.
     */
    Bytes bytes_;

    /**
     * @brief Fingerprint of the verified complete plaintext. Equality is never proof of identity.
     */
    Number fingerprint_ = 0;

    /**
     * @brief Include the entry, short path and hash directory in the cache budget.
     * @param frame Stored independent page.
     * @return Reserved bytes.
     */
    static Number Charge(const Bytes& frame) noexcept {
        return static_cast<Number>(frame.capacity()) + 384;
    }
};

}

#endif
