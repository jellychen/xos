/**
 * @file raster-clipping.h
 * @brief Packed camera clipping planes and their framebuffer coordinate scale.
 */

#ifndef NXR_RENDER_ADAPTER_RASTER_CLIPPING_H
#define NXR_RENDER_ADAPTER_RASTER_CLIPPING_H

#include "../core/pixel-size.h"
#include "../scene/clipping-plane.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Inward half-spaces expressed as homogeneous clip-space covectors.
 */
struct alignas(16) RasterClipping {
    /**
     * @brief Pixel-to-NDC scale in XY, plane count in Z and first intersecting plane in W.
     */
    glm::vec4 viewport_{};

    /**
     * @brief Tile origin in native pixels in XY and camera sample offset in clip units in ZW.
     */
    glm::vec4 raster_offset_{};

    /**
     * @brief Camera-specific plane equations in the order supplied by the Scene.
     */
    std::array<glm::vec4, kSceneClippingPlaneLimit> planes_{};

    /**
     * @brief Match an alternate framebuffer size and the jitter of its camera sample.
     * @param size Physical size of the framebuffer whose fragments the GPU will test.
     * @param shift Translation applied to normalized clip XY for this sample.
     */
    void SetRaster(PixelSize size, glm::vec2 shift = {}) noexcept {
        viewport_.x      = 2.0f / size.width_;
        viewport_.y      = 2.0f / size.height_;
        raster_offset_.z = shift.x;
        raster_offset_.w = shift.y;
        // Raster XY already includes the camera shift. Remove it in the plane's constant term.
        for (std::size_t i = 0; i < static_cast<std::size_t>(viewport_.z); ++i) {
            auto& plane = planes_[i];
            plane.w -= plane.x * shift.x + plane.y * shift.y;
        }
    }
};

static_assert(kSceneClippingPlaneLimit == 8);
static_assert(sizeof(RasterClipping) == 16 * (2 + kSceneClippingPlaneLimit));

}  // namespace XOS::Nerion::Detail
#endif
