/**
 * @file layer-color-matrix.h
 * @brief Retain a color matrix with the Skia filter compiled from it.
 */

#ifndef XOS_UI_RENDERER_LAYER_COLOR_MATRIX_H
#define XOS_UI_RENDERER_LAYER_COLOR_MATRIX_H

#include "include/core/SkColorFilter.h"
#include <array>

namespace XOS::UI::Detail {

/**
 * @brief Retain a color matrix with the Skia filter compiled from it.
 */
struct LayerColorMatrix {
    /**
     * @brief Matrix coefficients applied to the color channels.
     */
    std::array<float, 20> values_;

    /**
     * @brief Skia filter constructed from the latest coefficients.
     */
    sk_sp<SkColorFilter> filter_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_LAYER_COLOR_MATRIX_H
