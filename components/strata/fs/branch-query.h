/**
 * @file branch-query.h
 * @brief Public workspace branch metadata and operation parameters.
 */

#ifndef STRATA_FS_BRANCH_QUERY_H
#define STRATA_FS_BRANCH_QUERY_H

#include <cstddef>
#include <string>

namespace XOS::Strata {

/**
 * @brief Bytewise branch-name filters with an exclusive, non-pinning page cursor.
 */
struct BranchQuery {
    /**
     * @brief Include prefix, optional excluded prefix and last name of the prior page.
     */
    std::string prefix_, exclude_prefix_, cursor_;

    /**
     * @brief Maximum returned rows from one through a thousand.
     */
    std::size_t limit_ = 100;
};

}

#endif
