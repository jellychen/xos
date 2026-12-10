/**
 * @file canvas-metrics.cc
 * @brief Converts local layout dimensions to physical backing dimensions.
 */

#include "canvas-metrics.h"

#include <cmath>
#include <limits>

namespace XOS::UI {

/**
 * @brief Quantize the backing size while retaining exact logical coordinates and ratios.
 * @param logicalSize Untransformed view dimensions in logical pixels.
 * @param deviceTransform Current transform to physical pixels.
 * @return Parameters used by drawing and by callers preparing render content.
 */
CanvasMetrics CanvasMetrics::Resolve(SkSize logicalSize, const SkMatrix& deviceTransform) noexcept {
    const auto ratio =
        deviceTransform.isScaleTranslate()
            ? SkSize::Make(
                  std::abs(deviceTransform.getScaleX()), std::abs(deviceTransform.getScaleY()))
            : SkSize::Make(
                  std::hypot(deviceTransform.getScaleX(), deviceTransform.getSkewY()),
                  std::hypot(deviceTransform.getSkewX(), deviceTransform.getScaleY()));
    CanvasMetrics result{.logical_size_ = logicalSize, .pixel_ratio_ = ratio};
    const double  width  = std::ceil(static_cast<double>(logicalSize.width()) * ratio.width());
    const double  height = std::ceil(static_cast<double>(logicalSize.height()) * ratio.height());
    if (width > 0 && height > 0 && width <= std::numeric_limits<int>::max() &&
        height <= std::numeric_limits<int>::max()) {
        result.physical_size_ = SkISize::Make(static_cast<int>(width), static_cast<int>(height));
    }
    return result;
}

}
