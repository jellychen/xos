/**
 * @file drop-shadow.cc
 * @brief Tints blurred alpha and composites the shadow through the canvas.
 */

#include "drop-shadow.h"
#include "../core/failure.h"

#include "../core/canvas.h"
#include "../core/composite.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Creates an offset Gaussian alpha shadow.
 * @param offset Translation relative to the source.
 * @param sigma Blur standard deviation in pixels.
 * @param color Premultiplied shadow tint.
 */
DropShadow::DropShadow(Point offset, double sigma, std::uint32_t color)
    : offset_(offset), blur_(sigma), color_(color) {
    if (!std::isfinite(offset_.x_) || !std::isfinite(offset_.y_)) {
        Detail::Fail<std::invalid_argument>("Picasso shadow offset must be finite");
    }
}

/**
 * @brief Applies tint to filtered source alpha and draws both layers into a new image.
 * @param source Source image.
 * @return Owned image with the source over its translated shadow.
 */
std::unique_ptr<Image> DropShadow::Apply(const Image& source) const {
    auto result         = std::make_unique<Image>(source.Width(), source.Height());
    const auto [rx, ry] = blur_.PixelSupport();
    if (source.Pixels().empty() || (color_ >> 24) == 0 ||
        std::abs(offset_.x_) >= double(source.Width()) + rx + 1 ||
        std::abs(offset_.y_) >= double(source.Height()) + ry + 1) {
        source.CopyTo(*result);
        return result;
    }
    /**
     * @brief Counts halo pixels on the entering side and a bilinear guard at fractional offsets.
     * @param shift Translation toward the opposite side of this border.
     * @param radius Finite support of the blur along this axis.
     * @return Padding in source pixels.
     */
    const auto padding = [](double shift, int radius) {
        const int guard = std::floor(shift) != shift;
        return static_cast<int>(std::clamp(std::ceil(shift), 0.0, double(radius))) + guard;
    };
    const int left   = padding(offset_.x_, rx);
    const int right  = padding(-offset_.x_, rx);
    const int top    = padding(offset_.y_, ry);
    const int bottom = padding(-offset_.y_, ry);
    if (source.Width() > std::numeric_limits<int>::max() - left - right ||
        source.Height() > std::numeric_limits<int>::max() - top - bottom) {
        Detail::Fail<std::length_error>("Picasso shadow extent exceeds image limits");
    }
    std::unique_ptr<Image> filtered;
    if (left || right || top || bottom) {
        filtered =
            std::make_unique<Image>(source.Width() + left + right, source.Height() + top + bottom);
        Canvas(*filtered).DrawImage(source, {double(left), double(top)});
        blur_.Apply(*filtered, *filtered);
    } else {
        filtered = blur_.Apply(source);
    }
    for (auto& pixel : filtered->Pixels()) {
        pixel = Detail::ScalePixel(color_, pixel >> 24);
    }
    Canvas canvas(*result);
    canvas.DrawImage(*filtered, {offset_.x_ - left, offset_.y_ - top});
    canvas.DrawImage(source);
    return result;
}

}
