/**
 * @file table-cache.h
 * @brief Keep a column header and the labels in its visible row range.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CACHE_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CACHE_H

#include "table-text.h"
#include <memory>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Keep a column header and the labels in its visible row range.
 */
struct TableCache {
    /**
     * @brief Header used by the table cache.
     */
    TableText header_{true};

    /**
     * @brief Rows stored in order for the table cache.
     */
    std::vector<std::unique_ptr<TableText>> rows_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CACHE_H
