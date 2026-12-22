/**
 * @file view-response.h
 * @brief Describe ray-dependent material inputs without retaining the authoring graph.
 */

#ifndef NXR_NERION_RENDER_SVM_VIEW_RESPONSE_H
#define NXR_NERION_RENDER_SVM_VIEW_RESPONSE_H

#include "program.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <memory>
#include <span>

namespace XOS::Nerion {
class Texture;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Store one ray-dependent response per supported material channel in device order.
 * @details The compiler folds all uniform subexpressions and both linear endpoints.
 * The inactive representation is all zero and acts as a unit multiplier.
 */
struct ViewResponse final {
    /**
     * @brief Three consecutive rows per ray-dependent input, matching the device uniforms.
     */
    enum Slot : unsigned {
        /**
         * @brief Linear surface tint.
         */
        BASE,

        /**
         * @brief Radiance gain applied to the emitted RGB.
         */
        EMISSION,

        /**
         * @brief Perceptual roughness before microfacet conversion.
         */
        ROUGHNESS,

        /**
         * @brief Metalness, Toon fade width or the pure refraction index multiplier.
         * @details Resolve the active closure before applying any unit-interval clamp.
         */
        METALNESS,

        /**
         * @brief Number of packed channels, never a valid binding.
         */
        COUNT
    };

    /**
     * @brief Distance response tag in the gap between Facing and inactive terms.
     */
    static constexpr float kFalloff = -0.5f;

    /**
     * @brief Runtime program tag. Packed X and Y store relative offset and row count.
     */
    static constexpr float kProgram = -0.25f;

    /**
     * @brief Curve parameters and code, followed by two RGB endpoints.
     * @details Positive codes are exterior IORs. Codes at most -1 encode minus one
     * minus the facing exponent. Both angular curves store the normal in XYZ and
     * use the first endpoint alpha to select a custom normal. Distance responses
     * store exponent, smoothing and strength in XYZ. Their first endpoint alpha
     * is positive for clamped interpolation, negative for extrapolation and zero
     * when the output is connected directly.
     */
    using Term = std::array<glm::vec4, 3>;

    /**
     * @brief Inspect one input without evaluating the curve.
     * @param slot Destination material channel.
     * @return True when the channel has a runtime expression.
     */
    [[nodiscard]] bool Active(Slot slot) const noexcept {
        return terms_[slot][0].w != 0;
    }

    /**
     * @brief Evaluate a folded ray-dependent expression at one shading point.
     * @param slot Destination material channel.
     * @param normal Shading normal oriented to the incoming half-space.
     * @param view Unit vector toward the preceding path vertex.
     * @param front Whether the incident ray hit the exterior side.
     * @param distance Length of the current ray segment in scene units.
     * @param path Incident path state. Defaults to a camera ray.
     * @param camera Hit coordinates relative to the active camera.
     * @param point Geometric frame before evaluating any leaf-specific normal map.
     * @return Linear multiplier or one for an unused channel.
     */
    [[nodiscard]] glm::vec3 Evaluate(
        Slot                  slot,
        glm::vec3             normal,
        glm::vec3             view,
        bool                  front,
        float                 distance,
        const LightPathState& path   = {},
        glm::vec3             camera = {},
        const ShadingPoint&   point  = {}) const noexcept;

    /**
     * @brief Write the uniform rows without requiring a particular host structure alignment.
     * @param rows Contiguous material data reserved by the receiving device.
     */
    void Pack(std::span<glm::vec4, COUNT * 3> rows) const noexcept {
        for (unsigned slot = 0; slot < COUNT; ++slot) {
            for (unsigned i = 0; i < 3; ++i) {
                rows[3 * slot + i] = terms_[slot][i];
            }
        }
    }

    /**
     * @brief Immutable after publication, shared by all instances of the material.
     */
    std::array<Term, COUNT> terms_{};

    /**
     * @brief Optional program per channel, shared by interpreters and shader generators.
     */
    std::array<std::shared_ptr<const ShaderProgram>, COUNT> programs_{};

    /**
     * @brief Detect channels that require program data beyond the fixed parameters.
     * @return True if the backend must bind instructions or generated shader inputs.
     */
    [[nodiscard]] bool HasPrograms() const noexcept {
        for (const auto& program : programs_) {
            if (program) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Measure the material program extension, including the channel prefix.
     * @return Number of float4 storage rows required.
     */
    [[nodiscard]] unsigned TraceRows() const noexcept;

    /**
     * @brief Append instructions to the existing channel layout.
     * @param rows Writable trace storage containing exactly TraceRows vectors.
     */
    void PackTrace(std::span<glm::vec4> rows) const noexcept;

    /**
     * @brief Exact per-hit instructions for devices using texture-backed forward programs.
     */
    std::shared_ptr<const Texture> forward_image_;
};

}

#endif
