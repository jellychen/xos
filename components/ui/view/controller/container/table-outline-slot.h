/**
 * @file table-outline-slot.h
 * @brief Group the three cached paths for a visible outline cell.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_OUTLINE_SLOT_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_OUTLINE_SLOT_H

#include "table-shape.h"

namespace XOS::UI::Detail {

/**
 * @brief Group the three cached paths for a visible outline cell.
 */
struct TableOutlineSlot {
    using Shape = Detail::TableShape;

    /**
     * @brief Disclosure triangle path for this row.
     */
    Shape arrow_;

    /**
     * @brief Filled region behind the row symbol.
     */
    Shape fill_;

    /**
     * @brief Vector icon outline used when painting the row.
     */
    Shape icon_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_OUTLINE_SLOT_H
