/**
 * @file shadow-program.h
 * @brief Cached state for one GLES shadow depth program.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SHADOW_PROGRAM_H
#define NXR_RENDER_ADAPTER_GLES_SHADOW_PROGRAM_H

#include "gl.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Linked program and uniforms for rigid, skinned and displaced shadow casters.
 */
struct GlesShadowProgram {
    /**
     * @brief Program name, zero until the first use.
     */
    GLuint name_{};

    /**
     * @brief Local-to-light clip matrix and skin enable uniform locations.
     */
    GLint transform_{-1}, skinned_{-1};

    /**
     * @brief Active morph count uniform used by the same vertex stage as the color pass.
     */
    GLint morph_count_{-1};

    /**
     * @brief Displacement scale, bias, and map enable at material index four.
     */
    GLint displacement_{-1};

    /**
     * @brief Base alpha and vertex displacement coordinate rows within the material array.
     */
    GLint base_uv_{-1}, displacement_uv_{-1};

    /**
     * @brief Straight alpha, mask threshold and independent opacity-map enable flag.
     */
    GLint coverage_{-1};

    /**
     * @brief Rows selecting and transforming the alpha map UV in the fragment stage.
     */
    GLint alpha_uv_{-1};
};

}  // namespace XOS::Nerion::Detail
#endif
