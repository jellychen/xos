/**
 * @file markdown-table-cell.h
 * @brief Retains one parsed Markdown table cell until its column width is known.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_TABLE_CELL_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_TABLE_CELL_H

#include <cstddef>

namespace XOS::UI::Detail {

/**
 * @brief References the native run interval for one table cell.
 */
struct MarkdownTableCell {
    /**
     * @brief Index of the first run in this cell.
     */
    std::size_t first_ = 0;

    /**
     * @brief Exclusive end of the cell's source runs.
     */
    std::size_t last_ = 0;

    /**
     * @brief Zero-based column in its table.
     */
    std::size_t column_ = 0;

    /**
     * @brief Left padding as a fraction of unused column width in half units.
     */
    unsigned leading_halves_ = 0;

    /**
     * @brief Number of approximate monospace columns occupied by the cell.
     */
    std::size_t width_ = 0;
};

}

#endif
