/**
 * @file mesh-program.h
 * @brief Linked GLES unlit mesh program and its per-draw uniforms.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_MESH_PROGRAM_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_MESH_PROGRAM_H

#include "api.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Cache GLES locations for either unlit mesh output layout.
 */
struct GlesMeshProgram {
    /**
     * @brief Linked native program, or zero before initialization.
     */
    GLuint name_{};

    /**
     * @brief Local-to-clip transform for the current mesh.
     */
    GLint transform_{};

    /**
     * @brief Subpixel clip offset for native instance records.
     */
    GLint instance_clip_shift_{-1};

    /**
     * @brief Layout selector and common transforms for textured instance batches.
     */
    GLint instance_basis_{-1};

    /**
     * @brief Straight linear material color and opacity.
     */
    GLint tint_{};

    /**
     * @brief Minimum surviving alpha for cutout materials.
     */
    GLint alpha_threshold_{};

    /**
     * @brief Per-material opt-out from scene fog.
     */
    GLint no_fog_{};

    /**
     * @brief Whether the vertices use the draw's joint palette.
     */
    GLint skinned_{};

    /**
     * @brief Number of active morph targets.
     */
    GLint morph_count_{};

    /**
     * @brief First row of the base texture coordinate transform.
     */
    GLint base_uv_{};

    /**
     * @brief First row of the optional mirror's depth reconstruction and fade controls.
     */
    GLint planar_depth_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_GLES_MESH_PROGRAM_H
