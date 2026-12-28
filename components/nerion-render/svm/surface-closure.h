/**
 * @file surface-closure.h
 * @brief Keep one independent scattering model and its graph weight.
 */

#ifndef NXR_RENDER_SVM_SURFACE_CLOSURE_H
#define NXR_RENDER_SVM_SURFACE_CLOSURE_H

#include "program.h"
#include "../scene/material/surface.h"

#include <memory>
#include <span>

namespace XOS::Nerion::Detail {

struct ViewResponse;

/**
 * @brief Immutable leaf of a compiled closure set.
 * @details Each leaf retains its own normals, maps and angular responses.
 * Graph paths reaching the same leaf contribute to one combined weight.
 */
struct SurfaceClosure {
    /**
     * @brief Standalone scattering and emission parameters with no nested closure set.
     */
    MeshMaterial material_;

    /**
     * @brief Uniform weight or one when the multiplier is evaluated by the program.
     */
    float weight_{1.f};

    /**
     * @brief Optional scalar response to the incoming path and blend masks.
     */
    std::shared_ptr<const ShaderProgram> program_;

    /**
     * @brief Camera-only weight for raster draws when the multiplier is uniform.
     */
    float forward_weight_{1.f};

    /**
     * @brief Remaining fragment instructions. Null selects the uniform forward weight.
     */
    std::shared_ptr<const ShaderProgram> forward_program_;

    /**
     * @brief Shorter camera programs, null when every channel uses its original rows.
     */
    std::shared_ptr<const ViewResponse> forward_response_;

    /**
     * @brief Fold camera-event inputs after publication of the original transport program.
     * @details Call once before sharing a new closure. Ray length, masks, incidence and
     * geometry remain live. A failed specialization falls back to the transport rows.
     * @throws std::bad_alloc If a shorter program cannot be allocated.
     */
    void PrepareForward();

    /**
     * @brief Borrow the instructions still required by a forward fragment.
     * @return Rows owned by this closure or an empty span for a camera-uniform value.
     */
    [[nodiscard]] std::span<const glm::vec4> ForwardRows() const noexcept {
        return forward_program_ ? forward_program_->Rows() : std::span<const glm::vec4>{};
    }
};

}

#endif
