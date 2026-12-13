/**
 * @file draw-output.h
 * @brief Independent color output state.
 */

#ifndef XOS_GL_CONTEXT_DRAW_OUTPUT_H
#define XOS_GL_CONTEXT_DRAW_OUTPUT_H

#include <xos-gl-profile.h>

#if XOS_GL >= 30 || XOS_GLES >= 32
namespace XOS::GL::Detail {
/**
 * @brief Independent color output state.
 */

struct DrawOutput {
    /**
     * @brief Compares all captured members without inspecting padding.
     * @param other Reference value from the same native context.
     * @return True when the members match.
     */
    bool operator==(const DrawOutput& other) const noexcept = default;

#if XOS_GL >= 30 || XOS_GLES >= 32
    /**
     * @brief Per-output blending and channel masks.
     */
    GLboolean blend_{};
    GLint     channels_[4]{};
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief Independent blend func parameters.
     */
    GLint src_rgb_{};
    GLint dst_rgb_{};
    GLint src_alpha_{};
    GLint dst_alpha_{};
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief Independent blend equation parameters.
     */
    GLint equation_rgb_{};
    GLint equation_alpha_{};
#endif
};
}
#endif
#endif
