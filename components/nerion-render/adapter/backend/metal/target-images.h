/**
 * @file target-images.h
 * @brief ARC-owned native attachments for one reusable frame target slot.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_TARGET_IMAGES_H
#define NXR_RENDER_ADAPTER_METAL_TARGET_IMAGES_H

#import <Metal/Metal.h>

namespace XOS::Nerion::Detail {

/**
 * @brief ARC-owned native attachments for one reusable frame target slot.
 */
struct TargetImages {
    /**
     * @brief Optional offscreen color image.
     */
    id<MTLTexture> color_;

    /**
     * @brief Depth image allocated for 3D draws.
     */
    id<MTLTexture> depth_;

    /**
     * @brief Color samples resolved into color_ after the scene pass.
     */
    id<MTLTexture> multisample_color_;

    /**
     * @brief Depth samples kept across the opaque and transparent ranges of a scene.
     */
    id<MTLTexture> multisample_depth_;
};

}  // namespace XOS::Nerion::Detail
#endif
