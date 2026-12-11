/**
 * @file text-line.h
 * @brief Metrics for a horizontal line of laid-out text.
 */

#ifndef XOS_PICASSO_FONT_TEXT_LINE_H
#define XOS_PICASSO_FONT_TEXT_LINE_H

#include <cstddef>

namespace XOS::Picasso {

/**
 * @brief Identifies the retained UTF-8 text and positions its baseline.
 */
struct TextLine {
    /**
     * @brief Inclusive UTF-8 byte offset in the source string.
     */
    std::size_t byte_start_;

    /**
     * @brief Exclusive UTF-8 byte offset excluding line terminators and discarded wrap spaces.
     */
    std::size_t byte_end_;

    /**
     * @brief Offset from the supplied drawing origin after line alignment.
     */
    double x_;

    /**
     * @brief Distance downwards from the first baseline.
     */
    double baseline_;

    /**
     * @brief Horizontal advance of this line in user units.
     */
    double width_;
};

}

#endif
