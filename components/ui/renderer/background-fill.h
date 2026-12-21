/**
 * @file background-fill.h
 * @brief Resolution-independent fills for the common element background.
 */
#ifndef NXR_UI_RENDERER_BACKGROUND_FILL_H
#define NXR_UI_RENDERER_BACKGROUND_FILL_H

#include "include/core/SkBlendMode.h"
#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"
#include "common/container/inlined-vector.h"

#include <optional>

namespace XOS::UI {

struct GradientStop {
    float position_ = 0;
    SkColor color_ = SK_ColorTRANSPARENT;
    bool operator==(const GradientStop&) const = default;
};

/** Coordinates are fractions of the local bounds and may extend beyond the box.
 * For a radial, angular or diamond fill, from_ is the center. axis_ optionally
 * specifies the endpoint of the second basis vector for elliptic or tilted fills.
 * Stops are nondecreasing, including equal offsets for a hard transition.
 */
struct BackgroundFill {
    enum class Kind { SOLID, LINEAR, RADIAL, ANGULAR, DIAMOND };
    Kind kind_ = Kind::SOLID;
    SkColor color_ = SK_ColorTRANSPARENT;
    SkPoint from_{0, 0};
    SkPoint to_{1, 0};
    std::optional<SkPoint> axis_;
    Common::SmallVector<GradientStop, 4> stops_;
    float opacity_ = 1;
    SkBlendMode blend_ = SkBlendMode::kSrcOver;
    bool operator==(const BackgroundFill&) const = default;
};

/** Painted above content. Alignment does not change the Yoga layout or hit target. */
struct OutlineStroke {
    enum class Align { INSIDE, CENTER, OUTSIDE };
    float width_ = 1;
    BackgroundFill paint_;
    Align align_ = Align::INSIDE;
    Common::SmallVector<float, 2> dashes_;
    float phase_ = 0;
    bool operator==(const OutlineStroke&) const = default;
};

}

#endif
