/**
 * @file lit-program.h
 * @brief Linked GLES forward shader and its per-draw uniform locations.
 */

#ifndef NXR_ADAPTER_BACKEND_GLES_LIT_PROGRAM_H
#define NXR_ADAPTER_BACKEND_GLES_LIT_PROGRAM_H

#include "api.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Cache GLES uniform locations alongside the standard or clearcoat forward program.
 */
struct GlesLitProgram {
    /**
     * @brief Linked program name. Zero indicates that the variant is uninitialized.
     */
    GLuint name_{};

    /**
     * @brief Mesh local-to-clip transform.
     */
    GLint transform_{};

    /**
     * @brief Mesh local-to-world transform.
     */
    GLint model_{};

    /**
     * @brief Inverse-transpose normal transform with the model's orientation sign.
     */
    GLint normal_{};

    /**
     * @brief Base location of the packed material parameter array.
     */
    GLint material_{};

    /**
     * @brief Whether a draw uses skin joint matrices.
     */
    GLint skinned_{};

    /**
     * @brief Number of morph targets active in the current draw.
     */
    GLint morph_count_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_ADAPTER_BACKEND_GLES_LIT_PROGRAM_H
