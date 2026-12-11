/**
 * @file font-metrics.h
 * @brief Scaled vertical metrics for baseline-based interface layout.
 */

#ifndef XOS_PICASSO_FONT_FONT_METRICS_H
#define XOS_PICASSO_FONT_FONT_METRICS_H

namespace XOS::Picasso {

/**
 * @brief Signed horizontal-header metrics in user units, with positive y down in the canvas.
 */
struct FontMetrics {
    /**
     * @brief Distance above the baseline corresponding to the font ascender.
     */
    double ascent_;

    /**
     * @brief Distance below the baseline, the negated signed font descender.
     */
    double descent_;

    /**
     * @brief Additional signed spacing between successive line boxes.
     */
    double line_gap_;

    /**
     * @brief Recommended positive distance between baselines, with one em as the fallback.
     */
    double line_height_;
};

}

#endif
