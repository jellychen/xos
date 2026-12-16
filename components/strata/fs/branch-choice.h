/**
 * @file branch-choice.h
 * @brief Explicit, exact-path decisions for binary or text merge conflicts.
 */

#ifndef STRATA_FS_BRANCH_CHOICE_H
#define STRATA_FS_BRANCH_CHOICE_H

#include <cstdint>
#include <string>

namespace XOS::Strata {

/**
 * @brief Collision policy for an individual divergent path.
 */
enum class Resolution : std::uint8_t {
    /**
     * @brief Refuse the merge until the caller chooses.
     */
    CONFLICT,

    /**
     * @brief Keep the destination version, including deletion.
     */
    KEEP_DESTINATION,

    /**
     * @brief Adopt the complete source version, including deletion.
     */
    TAKE_SOURCE,

    /**
     * @brief Retain the destination and clone the source to a new unused name.
     */
    KEEP_BOTH
};

/**
 * @brief One explicit decision for a path changed by both sides.
 */
struct BranchChoice {
    /**
     * @brief Canonical absolute path that conflicted.
     */
    std::string path_;

    /**
     * @brief Safe default never selects a winner.
     */
    Resolution resolution_ = Resolution::CONFLICT;

    /**
     * @brief New absolute name for KEEP_BOTH only.
     */
    std::string save_as_;
};

}

#endif
