/**
 * @file summary.h
 * @brief Stores only the data needed by the workspace list and inspector.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_SUMMARY_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_SUMMARY_H

#include <components/strata/fs/workspace.h>
#include <vector>

namespace XOS::PocketFolder {

/**
 * @brief Read-only workspace data shared by the list and inspector.
 */
struct Summary {
    /**
     * @brief Logical payload size in bytes.
     */
    std::uint64_t bytes_ = 0;

    /**
     * @brief All retained snapshots, including those outside the recent list.
     */
    std::size_t count_ = 0;

    /**
     * @brief The actual working tree cursor, which can precede newer retained saves.
     */
    std::int64_t baseline_ = 0;

    /**
     * @brief Live edits relative to the cursor, independent of desktop access.
     */
    bool changed_ = false;

    /** @brief Host invalidation stamp sampled before reading the summary. */
    std::uint64_t host_stamp_ = 0;

    /**
     * @brief Three newest version identifiers, labels and dates without the free-form notes.
     */
    std::vector<Strata::Snapshot> recent_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_SUMMARY_H
