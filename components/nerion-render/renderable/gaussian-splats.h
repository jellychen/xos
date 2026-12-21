/**
 * @file gaussian-splats.h
 * @brief Scene node containing an immutable set of anisotropic 3D Gaussians.
 */

#ifndef NXR_RENDER_RENDERABLE_GAUSSIAN_SPLATS_H
#define NXR_RENDER_RENDERABLE_GAUSSIAN_SPLATS_H

#include "gaussian-splat.h"
#include "../scene/object-3d.h"
#include "../scene/texture-color-space.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion {

class GaussianProjectionCache;

/**
 * @brief Add a cloud loaded by GaussianSplatLoader to a Scene, with ordinary node transforms.
 * @details Each View projects the ellipses and orders their centers independently.
 */
class GaussianSplats final : public Object3D {
public:

    /**
     * @brief Retain immutable centers and optional view-dependent color coefficients.
     * @param splats Positive-scale Gaussian records.
     * @param harmonics Optional coefficients after the base term, per record and then per RGB
     * channel. Each channel has 3, 8 or 15 coefficients for degrees one through three.
     * @param colorSpace Transfer function used by authored color and harmonic coefficients.
     * @throws std::invalid_argument On invalid coordinates, scales, rotation or coefficient layout.
     */
    explicit GaussianSplats(
        std::vector<GaussianSplat> splats,
        std::vector<float>         harmonics  = {},
        TextureColorSpace          colorSpace = TextureColorSpace::LINEAR);

    /**
     * @brief Destroy the node and release its cached camera-specific buffers.
     */
    ~GaussianSplats() override;

    /**
     * @brief Borrow the normalized Gaussian records.
     * @return Immutable records valid for the node's lifetime.
     */
    [[nodiscard]] std::span<const GaussianSplat> Splats() const noexcept {
        return splats_;
    }

    /**
     * @brief Create an independent, lower-density cloud for interactive previews.
     * @param maximum Positive instance budget for the copy.
     * @return A new node with its own transform. Add it to the same group to switch quality.
     * @throws std::invalid_argument If the budget is zero.
     */
    [[nodiscard]] std::shared_ptr<GaussianSplats> CreatePreview(std::size_t maximum) const;

private:

    friend class GaussianProjectionCache;

    /**
     * @brief Retained authored data. The normalized rotation is shared by every View.
     */
    std::vector<GaussianSplat> splats_;
    std::vector<float>         harmonics_;
    TextureColorSpace          color_space_;

    /**
     * @brief Bounded cache of projected visible buffers, owned by this node.
     */
    std::unique_ptr<GaussianProjectionCache> projection_;
};

}  // namespace XOS::Nerion
#endif
