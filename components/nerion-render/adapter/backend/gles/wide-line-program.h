/**
 * @file wide-line-program.h
 * @brief Cached GLES shader bindings for wide-line instances.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_WIDE_LINE_PROGRAM_H
#define NXR_RENDER_ADAPTER_GLES_WIDE_LINE_PROGRAM_H

#include "api.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Retain the program, separate instance VAO and uniform locations for one EGL context.
 */
struct GlesWideLineProgram {
    /**
     * @brief Linked shader and its instanced attribute state.
     */
    GLuint name_{};
    GLuint vao_{};

    /**
     * @brief Transform, linear tint, physical width, dash and projection uniforms.
     */
    GLint transform_{};
    GLint tint_{};
    GLint raster_{};
    GLint dash_{};
    GLint projection_{};
};

}  // namespace XOS::Nerion::Detail
#endif
