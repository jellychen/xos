/**
 * @file block.h
 * @brief Allocated logical segment metadata.
 */

#ifndef STRATA_FS_BLOCK_H
#define STRATA_FS_BLOCK_H

#include <cstdint>

namespace XOS::Strata {

/**
 * @brief Identifies one mapped segment. Absent indices are implicit zeroes.
 */
struct Block {
    /**
     * @brief Zero-based segment number.
     */
    std::int64_t index_ = 0;

    /**
     * @brief Last revision that modified the segment.
     */
    std::int64_t version_ = 0;

    /**
     * @brief Workspace snapshot or imported legacy revision selecting this segment.
     */
    std::int64_t file_version_ = 0;
};

}

#endif
