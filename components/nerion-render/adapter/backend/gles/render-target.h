/**
 * @file render-target.h
 * @brief Owns the names for one cached framebuffer. The GLES device releases them with its context
 */

#ifndef NXR_RENDER_ADAPTER_GLES_RENDER_TARGET_H
#define NXR_RENDER_ADAPTER_GLES_RENDER_TARGET_H

#include "../../../core/types.h"

#include "gl.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Owns the names for one cached framebuffer. The GLES device releases them with its context
 * current.
 */
struct GlesRenderTarget {
    /**
     * @brief Extent of the color and optional depth attachments.
     */
    PixelSize size_;

    /**
     * @brief Framebuffer name with the configured attachments.
     */
    GLuint framebuffer_{};

    /**
     * @brief Sampleable RGBA8 color texture.
     */
    GLuint color_{};

    /**
     * @brief Whether the attachment uses floating-point linear RGBA16F.
     */
    bool hdr_{};

    /**
     * @brief Whether this color attachment is sampled through a fresh backdrop mip chain.
     */
    bool transmission_backdrop_{};

    /**
     * @brief Depth renderbuffer allocated on first use by a scene pass.
     */
    GLuint depth_{};

    /**
     * @brief The attached renderbuffer uses floating-point reverse depth.
     */
    bool reversed_depth_{};

    /**
     * @brief Depth texture replacing the renderbuffer when a later pass samples scene depth.
     */
    GLuint depth_texture_{};

    /**
     * @brief Scene raster framebuffer whose color is resolved into framebuffer_.
     */
    GLuint multisample_framebuffer_{};

    /**
     * @brief Color renderbuffer used only while rasterizing a multisampled scene.
     */
    GLuint multisample_color_{};

    /**
     * @brief Per-sample scene depth renderbuffer.
     */
    GLuint multisample_depth_{};

    /**
     * @brief Allocated sample count for the multisampled raster framebuffer.
     */
    unsigned samples_{1};
};

}  // namespace XOS::Nerion::Detail
#endif
