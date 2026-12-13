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
     * @details The shift toward the opposite edge and the finite support radius
     * determine the padding required in source pixels.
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
        /*
         * Copy only visible source words into the initially clear halo. The
         * mapped input may have row padding that is not part of the image.
         */
        for (int y = 0; y < source.Height(); ++y) {
            std::ranges::copy(source.Row(y), filtered->Row(y + top).begin() + left);
        }
        blur_.Apply(*filtered, *filtered);
    } else {
        filtered = blur_.Apply(source);
    }
    /*
     * An integer shift inside the retained support maps every output to
     * one valid mask sample. Fuse tinting, translation and source-over to
     * avoid a tinted intermediate and two complete image blends.
     */
    if (std::abs(offset_.x_) <= rx && std::abs(offset_.y_) <= ry &&
        std::trunc(offset_.x_) == offset_.x_ && std::trunc(offset_.y_) == offset_.y_) {
        const int    start = left - static_cast<int>(offset_.x_);
        const int    first = top - static_cast<int>(offset_.y_);
        const Image& mask  = *filtered;
        for (int y = 0; y < source.Height(); ++y) {
            const auto input  = source.Row(y);
            const auto alpha  = mask.Row(y + first).subspan(start, input.size());
            const auto output = result->Row(y);
            for (std::size_t x = 0; x < input.size(); ++x) {
                const auto shadow = Detail::ScalePixel(color_, alpha[x] >> 24);
                output[x]         = input[x] + Detail::ScalePixel(shadow, 255 - (input[x] >> 24));
            }
        }
        return result;
    }

    /*
     * Fractional translation must interpolate the already tinted samples.
     * The ordinary image sampler also clips offsets beyond the blur support.
     */
    for (auto& pixel : filtered->Pixels()) {
        pixel = Detail::ScalePixel(color_, pixel >> 24);
    }
    Canvas canvas(*result);
    canvas.DrawImage(*filtered, {offset_.x_ - left, offset_.y_ - top});
    canvas.DrawImage(source);
    return result;
}

}
