/**
 * @file shadow-draw.h
 * @brief Depth-only material parameters for a mesh casting shadows.
 */

#ifndef NXR_RENDER_ADAPTER_SHADOW_DRAW_H
#define NXR_RENDER_ADAPTER_SHADOW_DRAW_H

#include "draw.h"

#include <glm/matrix.hpp>
#include <glm/vec2.hpp>

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow only the parts of a mesh and material needed to rasterize its depth.
 */
struct ShadowDraw {
    /**
     * @brief Straight alpha and the mask cutoff carried by the color material.
     */
    glm::vec2 coverage_{1, 0};

    /**
     * @brief Independent green-channel coverage texture borrowed from the color material.
     */
    const std::shared_ptr<const Texture>& alpha_map_;

    /**
     * @brief Match the color vertex shader's displacement uniform layout.
     */
    glm::vec4 height_{};

    /**
     * @brief Vertex displacement map, when enabled.
     */
    std::shared_ptr<const Texture> displacement_map_;

    /**
     * @brief Side of the surface rendered into the light's depth image.
     */
    MaterialSide side_{MaterialSide::DOUBLE};

    /**
     * @brief Use clockwise front faces for a mirrored model transform.
     */
    bool mirrored_{};

    /**
     * @brief Whether the shader must discard pixels based on texture alpha.
     */
    bool alpha_mask_{};

    /**
     * @brief Extract the same mask and face settings used by the color material.
     * @param draw Caster with its material and model transform.
     */
    explicit ShadowDraw(const Draw& draw) : alpha_map_(draw.Material().AlphaMap()) {
        side_     = draw.Topology() == PrimitiveTopology::TRIANGLES ? draw.Material().ShadowSide()
                                                                    : MaterialSide::DOUBLE;
        mirrored_ = side_ != MaterialSide::DOUBLE && glm::determinant(glm::mat3(draw.model_)) < 0;
        const auto* surface     = draw.Material().Surface();
        const bool  mappedUnlit = draw.Material().MappedUnlit();
        if (surface) {
            coverage_         = {draw.Material().color_.a_, surface->alpha_test_};
            displacement_map_ = surface->displacement_map_;
            height_           = {
                0,
                surface->displacement_scale_,
                surface->displacement_bias_,
                displacement_map_ ? 1.0f : 0.0f};
        } else if (mappedUnlit) {
            // The shared forward descriptor stores authored tint alpha for Vulkan's mask.
            coverage_ = {draw.Material().color_.a_, draw.Material().UnlitAlphaThreshold(true)};
            if (coverage_.y > 0.0f) {
                coverage_.y = draw.Material().unlit_.alpha_cutoff_;
            }
        } else {
            // Shadow masks fold tint alpha into the texture threshold independently of alpha hash.
            coverage_ = {1, draw.Material().UnlitAlphaThreshold(true)};
        }
        // Shadow maps have one depth sample. A fixed cutoff approximates the beauty coverage.
        if (draw.AlphaToCoverage()) {
            constexpr float kShadowCoverageCutoff = 0.5f;
            const float     alpha                 = draw.Material().color_.a_;
            coverage_.y                           = surface || mappedUnlit
                                                        ? kShadowCoverageCutoff
                                                        : (alpha > 0 ? kShadowCoverageCutoff / alpha : 2.0f);
        }
        alpha_mask_ = coverage_.y > std::min(0.0f, coverage_.x);
    }

    /**
     * @brief Check whether a caster needs the surface vertex or alpha-cutout shader.
     * @param draw Caster whose surface and pose produced these shadow parameters.
     * @return True when the forward shader is needed to preserve its shadow silhouette.
     */
    [[nodiscard]] bool NeedsSurfaceShader(const Draw& draw) const noexcept {
        // Only rigid casters may use the basic depth vertex stage. It does not perform the
        // same deformation or displacement, and surface masks use their own texture layout.
        return draw.Material().UsesSurfaceShader() &&
               (alpha_mask_ || displacement_map_ || !draw.Palette().empty() ||
                !draw.Morph().empty());
    }
};

}  // namespace XOS::Nerion::Detail
#endif
