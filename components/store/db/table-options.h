/**
 * @file table-options.h
 * @brief Declares ordering and pagination controls for table queries.
 */

#ifndef NXR_COMPONENTS_STORE_DB_TABLE_OPTIONS_H
#define NXR_COMPONENTS_STORE_DB_TABLE_OPTIONS_H

#include <cstdint>

namespace XOS::Db {

/**
 * @brief Controls ordering and the window of rows read by a typed query.
 */
struct Selection {
    /**
     * @brief Maximum number of rows, or minus one for all rows.
     */
    std::int64_t limit_ = -1;

    /**
     * @brief Number of rows skipped after sorting.
     */
    std::int64_t offset_ = 0;

    /**
     * @brief Read the ordered column from highest to lowest when set.
     */
    bool descending_ = false;
};

}  // namespace XOS::Db

#endif
