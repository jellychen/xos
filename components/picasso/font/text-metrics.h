/**
 * @file text-metrics.h
 * @brief Logical dimensions of a measured, width-constrained text block.
 */

#ifndef XOS_PICASSO_FONT_TEXT_METRICS_H
#define XOS_PICASSO_FONT_TEXT_METRICS_H

#include <cstddef>

namespace XOS::Picasso {

/**
 * @brief Text layout dimensions in user units, independent of paint and canvas transforms.
 */
struct TextMetrics {
    /**
     * @brief Largest line advance, including a single glyph wider than the wrapping limit.
     */
    double width_ = 0;

    /**
     * @brief Sum of logical line heights, including explicitly empty lines.
     */
    double height_ = 0;

    /**
     * @brief Number of lines after wrapping, or zero for an empty input.
     */
    std::size_t line_count_ = 0;

    /**
     * @brief First baseline measured downward from the top of the first logical line box.
     */
    double first_baseline_ = 0;

    /**
     * @brief Last baseline measured downward from the same block top.
     */
    double last_baseline_ = 0;
};

}

#endif
