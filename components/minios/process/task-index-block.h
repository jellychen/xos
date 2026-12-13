/**
 * @file task-index-block.h
 * @brief Paged scheduler index storage.
 */

#ifndef MINIOS_PROCESS_TASK_INDEX_BLOCK_H
#define MINIOS_PROCESS_TASK_INDEX_BLOCK_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Groups overflow slots into a single allocation.
 */
template <typename Entry, unsigned Count>
struct TaskIndexBlock {
    /**
     * @brief Stable record and timer references for this page.
     */
    Entry entries_[Count];
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_TASK_INDEX_BLOCK_H
