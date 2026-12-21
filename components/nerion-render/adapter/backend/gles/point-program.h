/**
 * @file point-program.h
 * @brief GLES resources for one native or instanced point shader program.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_POINT_PROGRAM_H
#define NXR_RENDER_ADAPTER_GLES_POINT_PROGRAM_H

#include "api.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Names and cached uniforms created and released by the owning GLES context.
 */
struct GlesPointProgram {
    /**
     * @brief Vertex array and linked shader program for this raster path.
     */
    GLuint vao_{};
    GLuint name_{};

    /**
     * @brief Uniform slots matching the common matrix, tint, raster data and texture transform.
     */
    GLint transform_{};
    GLint tint_{};
    GLint raster_{};
    GLint uv_x_{};
    GLint uv_y_{};

    /**
     * @brief Active target count uniform for programs that read the morph texture.
     */
    GLint morph_count_{-1};

    /**
     * @brief First authored element for a morphed quad draw, indexed by the local instance ID.
     */
    GLint first_{-1};
};

}  // namespace XOS::Nerion::Detail
#endif
