/**
 * @file batch-report.h
 * @brief Owns results for the processed prefix of a batch.
 */

#ifndef XOS_WORKSPACE_BATCH_REPORT_H
#define XOS_WORKSPACE_BATCH_REPORT_H

#include "batch-item.h"

#include <cstddef>
#include <vector>

namespace XOS {

/**
 * @brief Owns results for the processed prefix of a batch.
 */
struct WorkspaceBatchReport {
    /**
     * @brief Operation results in input order, including failures.
     */
    std::vector<WorkspaceBatchItem> items_;

    /**
     * @brief True if a callback stopped the batch before the next operation.
     */
    bool cancelled_ = false;

    /**
     * @brief Number of failed operations in the processed prefix.
     */
    std::size_t failed_ = 0;
};

}

#endif
