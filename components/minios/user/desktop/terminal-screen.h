/**
 * @file terminal-screen.h
 * @brief Fixed-size character grid for one terminal screen.
 */

#ifndef MINIOS_USER_DESKTOP_TERMINAL_SCREEN_H
#define MINIOS_USER_DESKTOP_TERMINAL_SCREEN_H

#include <stdint.h>

namespace XOS::MiniOS::User {

/**
 * @brief One screen buffer with its own cursor and circular row origin.
 */
struct Screen {
    /**
     * @brief Total rows available for the visible screen and retained history.
     */
    static constexpr int row_count_ = 64;

    /**
     * @brief Maximum cells per row.
     */
    static constexpr int column_count_ = 64;

    /**
     * @brief Character cells of visible and retained rows, indexed by physical row.
     */
    char glyphs_[row_count_][column_count_];

    /**
     * @brief Foreground palette index for each glyph.
     */
    uint8_t inks_[row_count_][column_count_];

    /**
     * @brief Storage index of the first visible row in the circular grid.
     */
    int top_;

    /**
     * @brief Retained rows above the visible origin.
     */
    int history_;

    /**
     * @brief Active cursor in screen-relative character cells.
     */
    int row_;

    /**
     * @brief Active cursor column in cells.
     */
    int column_;

    /**
     * @brief Last saved cursor in screen-relative character cells.
     */
    int saved_row_;

    /**
     * @brief Column restored by the cursor restore sequence.
     */
    int saved_column_;

    /**
     * @brief Wrap before the next printable glyph following a full row.
     */
    bool wrap_;
};

}  // namespace XOS::MiniOS::User

#endif
