/**
 * @file gaussian-blur.h
 * @brief Separable Gaussian blur of premultiplied CPU images.
 */

#ifndef XOS_PICASSO_EFFECT_GAUSSIAN_BLUR_H
#define XOS_PICASSO_EFFECT_GAUSSIAN_BLUR_H

#include "../images/image.h"

#include <memory>
#include <utility>

namespace XOS::Picasso {

namespace Detail {
struct BoxKernel;
struct LayerBlur;
}

class ImageSnapshot;
class BlurWorkspace;

/**
 * @brief Selects a Gaussian kernel or its sliding box approximation.
 */
enum class BlurQuality {
    /**
     * @brief Uses direct Gaussian weights for small sigmas and three moving boxes for larger ones.
     */
    FAST,

    /**
     * @brief Uses normalized discrete Gaussian weights truncated at three standard deviations.
     */
    EXACT,
};

/**
 * @brief Chooses how blur samples are extended beyond an image.
 */
enum class BlurEdge {
    /**
     * @brief Uses transparent black outside the source.
     */
    TRANSPARENT,

    /**
     * @brief Extends the nearest edge pixel.
     */
    CLAMP,
};

/**
 * @brief Blurs an image along two separable axes without changing its dimensions.
 */
class GaussianBlur {
public:

    /**
     * @brief Creates an isotropic Gaussian blur.
     * @param sigma Standard deviation in pixels, in [0, 256].
     * @param quality Gaussian kernel or fast approximation.
     * @param edge Behavior outside the source.
     * @throws std::invalid_argument If sigma is outside the supported range.
     */
    explicit GaussianBlur(
        double      sigma,
        BlurQuality quality = BlurQuality::FAST,
        BlurEdge    edge    = BlurEdge::TRANSPARENT);

    /**
     * @brief Creates an anisotropic Gaussian blur.
     * @param sigmaX Horizontal standard deviation in pixels, in [0, 256].
     * @param sigmaY Vertical standard deviation in pixels, in [0, 256].
     * @param quality Gaussian kernel or fast approximation.
     * @param edge Behavior outside the source.
     * @throws std::invalid_argument If either sigma is outside the supported range.
     */
    GaussianBlur(
        double      sigmaX,
        double      sigmaY,
        BlurQuality quality = BlurQuality::FAST,
        BlurEdge    edge    = BlurEdge::TRANSPARENT);

    /**
     * @brief Writes blurred pixels into a matching target.
     * @details A tracked source uses its generation. A mutable untracked source verifies
     * all visible input pixels before reusing a retained result. Limits are owned by the image.
     * @param source Input image. It may also be the destination.
     * @param destination Output image of the same size.
     * @throws std::invalid_argument If image dimensions differ.
     */
    void Apply(const Image& source, Image& destination) const;

    /**
     * @brief Filters current pixels using scratch retained across frames.
     * @param source Input raster which may also be the destination.
     * @param destination Same-sized writable output.
     * @param workspace Exclusive workspace for this operation.
     * @throws std::invalid_argument If source and destination dimensions differ.
     */
    void Apply(const Image& source, Image& destination, BlurWorkspace& workspace) const;

    /**
     * @brief Allocates and returns a blurred image.
     * @param source Input image, borrowed for the operation.
     * @return Owned blurred image.
     */
    [[nodiscard]] std::unique_ptr<Image> Apply(const Image& source) const;

    /**
     * @brief Gets immutable filtered pixels, reusable when the snapshot's cache budget permits.
     * @param source Captured native pixels.
     * @return Shared output that can be passed directly to Canvas::DrawImage.
     */
    [[nodiscard]] std::shared_ptr<const Image> Apply(const ImageSnapshot& source) const;

    /**
     * @brief Writes the filtered snapshot into another image, including a mapped target.
     * @param source Captured native pixels.
     * @param destination Writable raster of the same dimensions.
     */
    void Apply(const ImageSnapshot& source, Image& destination) const;

    /**
     * @brief Reports how far the kernel can sample beyond a destination pixel.
     * @return Horizontal and vertical support radii in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSupport() const noexcept;

private:

    /**
     * @brief Resolve device eligibility without exposing the filter representation.
     */
    friend struct Detail::BoxKernel;

    /**
     * @brief Choose the same reduced sampling grid for raster and device layers.
     */
    friend struct Detail::LayerBlur;

    /**
     * @brief Reuses a filtered result only after comparing all visible source pixels.
     * @param source Image carrying a bounded cache, potentially edited through an old alias.
     * @param destination Output of the same dimensions.
     * @param workspace Per-call temporary buffers used on cache admission or refresh.
     * @return True when the requested destination has been fully written.
     */
    bool ApplyVerified(const Image& source, Image& destination, BlurWorkspace& workspace) const;

    /**
     * @brief Compares every parameter that determines a filtered pixel.
     * @param other Filter applied to the same source.
     * @return True when both kernels and their edge rules match.
     */
    bool operator==(const GaussianBlur& other) const noexcept = default;

    /**
     * @brief Horizontal standard deviation in pixels.
     */
    double sigma_x_;

    /**
     * @brief Vertical standard deviation in pixels.
     */
    double sigma_y_;

    /**
     * @brief Quality setting that selects the convolution kernel.
     */
    BlurQuality quality_;

    /**
     * @brief Sample extension at image boundaries.
     */
    BlurEdge edge_;
};

}

#endif
