/**
 * @file background-fill.h
 * @brief Resolution-independent fills for the common element background.
 */

#ifndef NXR_UI_RENDERER_BACKGROUND_FILL_H
#define NXR_UI_RENDERER_BACKGROUND_FILL_H

#include "gradient-stop.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"
#include "common/container/inlined-vector.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Coordinates are fractions of the local bounds and may extend beyond the box.
 * For a radial, angular or diamond fill, from_ is the center. axis_ optionally
 * specifies the endpoint of the second basis vector for elliptic or tilted fills.
 * Stops are nondecreasing, including equal offsets for a hard transition.
 */
struct BackgroundFill {
    /**
     * @brief Selects the representation or behavior for this operation.
     */
    enum class Kind {
        /**
         * @brief Solid kind for the background fill.
         */
        SOLID,

        /**
         * @brief Linear kind for the background fill.
         */
        LINEAR,

        /**
         * @brief Radial kind for the background fill.
         */
        RADIAL,

        /**
         * @brief Angular kind for the background fill.
         */
        ANGULAR,

        /**
         * @brief Diamond kind for the background fill.
         */
        DIAMOND
    };

    /**
     * @brief Paint source used to interpret the remaining fill settings.
     */
    Kind kind_ = Kind::SOLID;

    /**
     * @brief Color used when painting the current content.
     */
    SkColor color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Start position of the gradient.
     */
    SkPoint from_{0, 0};

    /**
     * @brief End position of the gradient.
     */
    SkPoint to_{1, 0};

    /**
     * @brief Orientation used to evaluate the gradient.
     */
    std::optional<SkPoint> axis_;

    /**
     * @brief Ordered color samples used for interpolation.
     */
    Common::SmallVector<GradientStop, 4> stops_;

    /**
     * @brief Opacity multiplier from transparent zero to opaque one.
     */
    float opacity_ = 1;

    /**
     * @brief Blend operation applied over the preceding fill.
     */
    SkBlendMode blend_ = SkBlendMode::kSrcOver;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const BackgroundFill&) const = default;
};

}

#include "outline-stroke.h"
#endif
