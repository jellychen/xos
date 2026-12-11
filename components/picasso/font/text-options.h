/**
 * @file text-options.h
 * @brief Simple horizontal text alignment and wrapping settings.
 */

#ifndef XOS_PICASSO_FONT_TEXT_OPTIONS_H
#define XOS_PICASSO_FONT_TEXT_OPTIONS_H

#include <limits>

namespace XOS::Picasso {

/**
 * @brief Positions each line within a finite layout width.
 */
enum class TextAlign {
    /**
     * @brief Start each line at the left edge.
     */
    LEFT,

    /**
     * @brief Center each line in the box.
     */
    CENTER,

    /**
     * @brief Align line ends to the right edge.
     */
    RIGHT,
};

/**
 * @brief Options for left-to-right UTF-8 text measured in user coordinates.
 */
struct TextOptions {
    /**
     * @brief Positive em size in user units.
     */
    double size_ = 16;

    /**
     * @brief Positive line width. Positive infinity disables automatic wrapping.
     */
    double max_width_ = std::numeric_limits<double>::infinity();

    /**
     * @brief Baseline spacing. Zero uses the font's horizontal header metrics.
     */
    double line_height_ = 0;

    /**
     * @brief Horizontal line alignment within max_width_.
     */
    TextAlign align_ = TextAlign::LEFT;

    /**
     * @brief Compares every shaping-independent layout setting for exact reuse.
     * @param other Options to compare.
     * @return Whether the layout inputs are identical.
     */
    [[nodiscard]] bool operator==(const TextOptions& other) const noexcept = default;
};

}

#endif
