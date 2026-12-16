/**
 * @file branch.h
 * @brief Public workspace branch metadata and operation parameters.
 */

#ifndef STRATA_FS_BRANCH_H
#define STRATA_FS_BRANCH_H

#include <cstdint>
#include <string>

namespace XOS::Strata {

/**
 * @brief A named reference to a retained immutable workspace version.
 */
struct Branch {
    /**
     * @brief Name, source branch at creation, current head and original fork point.
     * A new volume has an implicit main with a zero head until its first snapshot.
     */
    std::string  name_, from_;
    std::int64_t head_ = 0, base_ = 0;

    /**
     * @brief Whether new snapshots advance this reference.
     */
    bool active_ = false;

    /**
     * @brief Ancestry node for this head. Use head_ for file reads and checkout.
     */
    std::int64_t node_ = 0;

    /**
     * @brief Stable publication namespace for this lifetime of the branch name.
     */
    std::int64_t generation_ = 0;
};

}

#endif
