/**
 * @file gradient-stop.h
 * @brief Identify an interpolation color and normalized gradient position.
 */

#ifndef XOS_UI_RENDERER_GRADIENT_STOP_H
#define XOS_UI_RENDERER_GRADIENT_STOP_H

#include "include/core/SkColor.h"

namespace XOS::UI {

/**
 * @brief Identify an interpolation color and normalized gradient position.
 */
struct GradientStop {
    /**
     * @brief Normalized position along the gradient axis.
     */
    float position_ = 0;

    /**
     * @brief Color sampled at this stop.
     */
    SkColor color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const GradientStop&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_RENDERER_GRADIENT_STOP_H
