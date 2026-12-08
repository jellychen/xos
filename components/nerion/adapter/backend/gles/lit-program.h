/**
 * @file lit-program.h
 * @brief Linked GLES forward shader and its per-draw uniform locations.
 */

#ifndef NXR_ADAPTER_BACKEND_GLES_LIT_PROGRAM_H
#define NXR_ADAPTER_BACKEND_GLES_LIT_PROGRAM_H

#include "api.h"
#include "../../lit-material-binding.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Cache GLES uniform locations for lit and normal-color programs.
 */
struct GlesLitProgram {
    /**
     * @brief Linked program name. Zero indicates that the variant is uninitialized.
     */
    GLuint name_{};

    /**
     * @brief Borrowed general program if the driver cannot link this specialized variant.
     */
    const GlesLitProgram* fallback_{};

    /**
     * @brief Mesh local-to-clip transform.
     */
    GLint transform_{};

    /**
     * @brief Subpixel clip offset for native instance records.
     */
    GLint instance_clip_shift_{-1};

    /**
     * @brief Mesh local-to-world transform.
     */
    GLint model_{};

    /**
     * @brief Inverse-transpose normal transform with the model's orientation sign.
     */
    GLint normal_{};

    /**
     * @brief Packed material array or the normal-color shader's opacity and flat shading controls.
     */
    GLint material_{};

    /**
     * @brief Default uniforms belong to this program and survive binding another program.
     */
    mutable LitMaterialBinding bound_material_;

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
