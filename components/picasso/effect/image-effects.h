/**
 * @file image-effects.h
 * @brief Ordered, source-space image filters shared by image and mask draws.
 */

#ifndef XOS_PICASSO_EFFECT_IMAGE_EFFECTS_H
#define XOS_PICASSO_EFFECT_IMAGE_EFFECTS_H

#include "color-filter.h"
#include "drop-shadow.h"
#include "gaussian-blur.h"

#include <memory>
#include <variant>
#include <vector>

namespace XOS::Picasso {

/**
 * @brief Builds a sequence of same-size effects in source pixel coordinates.
 * @details Each stage receives the preceding stage's quantized premultiplied pixels.
 * Paint snapshots the sequence when installed. Separate draws share no scratch storage.
 */
class ImageEffects {
public:

    /**
     * @brief Append a straight RGBA transform, retaining its coefficients by value.
     * @param filter Channel transform evaluated before subsequent stages.
     * @throws std::bad_alloc If the sequence cannot grow.
     */
    void Add(const ColorFilter& filter);

    /**
     * @brief Append an isotropic or anisotropic Gaussian pass.
     * @param blur Kernel and edge treatment in source pixels.
     * @throws std::bad_alloc If the sequence cannot grow.
     */
    void Add(const GaussianBlur& blur);

    /**
     * @brief Append a tinted shadow behind the current image, clipped to its extent.
     * @param shadow Offset, blur and premultiplied shadow color.
     * @throws std::bad_alloc If the sequence cannot grow.
     */
    void Add(const DropShadow& shadow);

    /**
     * @brief Check whether drawing can borrow the original pixels directly.
     * @return True when the sequence contains no stages.
     */
    [[nodiscard]] bool IsEmpty() const noexcept {
        return stages_.empty();
    }

    /**
     * @brief Evaluate the stages in insertion order without changing the input.
     * @param source Original pixels borrowed for this call, including strided images.
     * @return Independently owned filtered image, or a copy for an empty sequence.
     * @throws std::bad_alloc If temporary storage is unavailable.
     * @throws std::length_error If a shadow halo exceeds image limits.
     */
    [[nodiscard]] std::unique_ptr<Image> Apply(const Image& source) const;

private:

    friend struct Xpu::Detail::LayerEffects;

    /**
     * @brief Value-owned filter parameters, independent of the builder's callers.
     */
    using Stage = std::variant<ColorFilter, GaussianBlur, DropShadow>;

    /**
     * @brief Ordered operations. Intermediate values are local to Apply.
     */
    std::vector<Stage> stages_;
};

}

#endif
