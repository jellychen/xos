/**
 * @file branch-result.h
 * @brief Public workspace branch metadata and operation parameters.
 */

#ifndef STRATA_FS_BRANCH_RESULT_H
#define STRATA_FS_BRANCH_RESULT_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Strata {

/**
 * @brief Committed branch change, or the still-current destination and bounded conflict report.
 */
struct BranchResult {
    /**
     * @brief Result head, previous destination head, incoming head and common ancestor.
     */
    std::int64_t head_ = 0, previous_ = 0, source_ = 0, base_ = 0;

    /**
     * @brief True for an unchanged result or direct descendant advance, respectively.
     */
    bool unchanged_ = false, fast_forward_ = false;

    /**
     * @brief First twenty conflicting or policy-resolved paths and their complete counts.
     */
    std::vector<std::string> conflicts_, overwritten_;
    std::int64_t             conflict_count_ = 0, overwritten_count_ = 0;

    /**
     * @brief Result, original destination, observed source and merge-base graph identities.
     * @details The source node remains the observed branch tip when at_ selects an older commit.
     */
    std::int64_t node_ = 0, previous_node_ = 0, source_node_ = 0, base_node_ = 0;

    /**
     * @brief Publication receipt, including the original layer on a retry after main moved.
     * @details Zero on error or merge. An equal tree with no new layer returns the current node.
     */
    std::int64_t publication_ = 0;
};

}

#endif
