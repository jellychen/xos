/**
 * @file handle.h
 * @brief Per-open access flags, cursor and non-owning cache hints.
 */

#ifndef STRATA_FS_HANDLE_H
#define STRATA_FS_HANDLE_H

#include "page-location.h"

#include <string>

namespace XOS::Strata::Detail {

/**
 * @brief Private open description. Detached names start with @ and cannot be opened by path.
 */
struct Handle {
    /**
     * @brief Canonical live name or private detached object name.
     */
    std::string path_;

    /**
     * @brief Original access and append flags.
     */
    int flags_ = 0;

    /**
     * @brief Position in the dense list of active descriptor numbers.
     */
    std::uint32_t active_ = 0;

    /**
     * @brief Descriptor cursor in bytes. Positioned operations leave it unchanged.
     */
    Number offset_ = 0;

    /**
     * @brief Last pending file slot. Always revalidate the name after group changes.
     */
    std::size_t slot_ = 0;

#ifndef STRATA_NO_CACHE
    /**
     * @brief Avoid repeating the link walk for a full read after cache eviction.
     */
    PageLocation location_{};

    /**
     * @brief Non-owning links between descriptions in the same name bucket.
     */
    int previous_ = 0, next_ = 0;
#endif
};

}

#endif
