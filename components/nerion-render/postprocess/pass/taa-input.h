/**
 * @file taa-input.h
 * @brief Identifies the projection and clear color of a progressively sampled View.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_TAA_INPUT_H
#define NXR_RENDER_POSTPROCESS_PASS_TAA_INPUT_H

#include "environment-state.h"

#include <array>
#include <cstdint>
#include <memory>

namespace XOS::Nerion {
class MeshMaterial;
class Scene;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Compare stable shot inputs before continuing or reusing temporal accumulation.
 */
struct TaaInput {
    /**
     * @brief Identity of the borrowed scene and its View's explicit reset revision.
     */
    const Scene*  scene_{};
    std::uint64_t revision_{};

    /**
     * @brief World-space eye, forward and up, stored as consecutive XYZ triples.
     */
    std::array<float, 9> pose_{};

    /**
     * @brief Camera bounds on the near plane ordered left, right, bottom and top.
     */
    std::array<float, 4> bounds_{};

    /**
     * @brief Normalized View scale and offset, followed by straight linear RGBA clear color.
     */
    std::array<float, 4> viewport_{};
    std::array<float, 4> clear_{};

    /**
     * @brief Near/far clip planes, camera visibility mask and projection type.
     */
    float         near_{};
    float         far_{};
    std::uint32_t layers_{};
    bool          orthographic_{};

    /**
     * @brief Repaint a completed View when the scene's object-outline switch changes.
     */
    bool object_outlines_enabled_{};

    /**
     * @brief Discard accumulated scene color when the effective quality preset is switched.
     */
    bool high_quality_rendering_{};

    /**
     * @brief Geometry version published before these samples were recorded.
     */
    std::uint64_t geometry_generation_{};

    /**
     * @brief Keep the sampled override's identity alive until this history is replaced.
     */
    std::shared_ptr<const MeshMaterial> override_material_;

    /**
     * @brief Final color includes both the illuminated scene and its visible background.
     */
    EnvironmentState environment_;

    /**
     * @brief Compare every input that must remain stable across scene samples.
     * @param other Previous shot inputs.
     * @return True when the camera, clear and explicit scene revision match.
     */
    bool operator==(const TaaInput& other) const = default;
};

}  // namespace XOS::Nerion::Detail
#endif
