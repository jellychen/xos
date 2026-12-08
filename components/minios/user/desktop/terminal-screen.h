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
     * @brief Maximum retained rows and columns in character cells.
     */
    static constexpr int row_count_    = 64;
    static constexpr int column_count_ = 64;

    /**
     * @brief Characters and foreground palette indices, including hidden history rows.
     */
    char    glyphs_[row_count_][column_count_];
    uint8_t inks_[row_count_][column_count_];
    /**
     * @brief Circular origin and number of retained rows preceding it.
     */
    int top_;
    int history_;
    /**
     * @brief Active cursor in screen-relative character cells.
     */
    int row_;
    int column_;
    /**
     * @brief Last saved cursor in screen-relative character cells.
     */
    int saved_row_;
    int saved_column_;
    /**
     * @brief Wrap before the next printable glyph following a full row.
     */
    bool wrap_;
};

}  // namespace XOS::MiniOS::User

#endif
