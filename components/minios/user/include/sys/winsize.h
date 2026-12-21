/**
 * @file winsize.h
 * @brief Shared terminal geometry for the native and compatibility interfaces.
 */

#ifndef MINIOS_USER_SYS_WINSIZE_H
#define MINIOS_USER_SYS_WINSIZE_H

/**
 * @brief Character and pixel dimensions of a terminal window.
 */
struct winsize {
    /**
     * @brief Rows of character cells.
     */
    unsigned short ws_row;

    /**
     * @brief Columns of character cells.
     */
    unsigned short ws_col;

    /**
     * @brief Display width in pixels, or zero when unspecified.
     */
    unsigned short ws_xpixel;

    /**
     * @brief Display height in pixels, or zero when unspecified.
     */
    unsigned short ws_ypixel;
};

#endif
