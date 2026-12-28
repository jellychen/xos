/**
 * @file trace-surface.h
 * @brief Evaluate captured Nerion materials at triangle hits.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SURFACE_H
#define NXR_RENDER_TRACER_TRACE_SURFACE_H

#include "trace-hit.h"
#include "trace-ray.h"
#include "trace-scene.h"
#include "../svm/light-path-state.h"
#include "../svm/conductor.h"
#include "../scene/material/microfacet-model.h"

namespace XOS::Nerion::Detail {

struct TraceClosureScratch;

/**
 * @brief Material evaluation in the local scattering frame at an accepted hit.
 */
struct TraceSurface {
    /**
     * @brief World position, shading normal and oriented geometric normal.
     */
    glm::vec3 position_{}, normal_{}, geometric_{};

    /**
     * @brief Unperturbed surface and GGX masking parameter for an authored normal.
     * A negative squared width disables this correction for ordinary geometry.
     */
    glm::vec3 smooth_normal_{};
    float     bump_alpha_squared_{-1};

    /**
     * @brief Linear base reflectance, dielectric Fresnel color and emitted radiance.
     * @details Toon reuses specular for its core angle, fade width and cone cap height.
     * Microfiber stores inverse scale, shear and albedo. Velvet stores inverse variance.
     * A portal stores the world destination in specular, matching its device record.
     */
    glm::vec3 color_{1}, specular_{}, emission_{};

    /**
     * @brief Perceptual roughness, metallic fraction and clearcoat lobe parameters.
     */
    float     roughness_{1}, metalness_{}, coat_{}, coat_roughness_{};
    glm::vec3 coat_normal_{};
    glm::vec3 gloss_scale_{1};

    /**
     * @brief Distinct graph reflection law, effective dielectric IOR and diffuse layer weight.
     */
    MicrofacetModel microfacet_{MicrofacetModel::STANDARD};
    float           specular_ior_{1.5f}, diffuse_weight_{1.f};

    /**
     * @brief Energy multiplier for the dielectric lobe and the metallic F82 tint coefficient.
     */
    glm::vec3 dielectric_scale_{1}, f82_{};

    /**
     * @brief Principled glass recovery and tinted reflectance at normal incidence.
     * @details Glass uses the physical IOR before the artist's specular adjustment.
     */
    glm::vec3 glass_scale_{1}, glass_f0_{};

    /**
     * @brief Optical constants borrowed from the captured scene for this hit.
     */
    const Conductor* conductor_{};

    /**
     * @brief Artist-authored baked diffuse contribution, ambient occlusion, and toon ramp.
     */
    glm::vec3      baked_{};
    float          ambient_occlusion_{1};
    const Texture* toon_gradient_{};

    /**
     * @brief Sheen color and roughness, and perceptual roughness of the diffuse lobe.
     */
    glm::vec3 sheen_{};
    float     sheen_roughness_{}, diffuse_roughness_{};

    /**
     * @brief Oriented frame and signed TraceAnisotropy control for base reflection.
     * @details Graph widths scale reciprocally up to saturation. Imported
     * materials broaden only the first axis. Thin film is independent.
     */
    glm::vec3 tangent_{};
    float     anisotropy_{}, film_{}, film_ior_{1.3f}, film_thickness_{};

    /**
     * @brief Transmission fraction, material IOR and Beer-Lambert absorption per scene unit.
     * @details A portal has no extinction. Its absorption lanes contain the outgoing direction.
     */
    float     transmission_{}, ior_{1.5f};
    glm::vec3 absorption_{};

    /**
     * @brief Zero-thickness transmission exits parallel to the entry ray in the smooth limit.
     */
    bool thin_walled_{};

    /**
     * @brief Apply the surface color at every glass scattering event.
     */
    bool tint_interface_{};

    /**
     * @brief Front-face orientation and terminal unlit shading.
     */
    bool front_{}, unlit_{}, diffuse_only_{}, toon_{}, shadow_catcher_{};

    /**
     * @brief Total camera matte weight. Independent of stochastic surface visibility.
     */
    float holdout_{};
};

/**
 * @brief Evaluate sidedness, clipping and texture coverage before shading the intersection.
 * @param scene Immutable trace geometry and materials.
 * @param ray World-space query whose heading determines sidedness.
 * @param hit Triangle index and barycentrics.
 * @param eligible Optional output set for visible geometry before alpha testing.
 * @return Retention probability in [0, 1].
 */
[[nodiscard]] float TraceCoverage(
    const TraceScene& scene,
    const TraceRay&   ray,
    const TraceHit&   hit,
    bool*             eligible = nullptr) noexcept;

/**
 * @brief Resolve the scattering parameters for a retained triangle intersection.
 * @param scene Immutable trace geometry and materials.
 * @param ray World-space query.
 * @param hit Accepted intersection.
 * @param path Incident ray flags and all counters. The camera flag determines whether the segment
 * starts on the camera near plane.
 * @param scratch Receives any independent lobes and reusable mask samples.
 * @return Single surface or the aggregate emission and guides of a layered surface.
 * @throws std::bad_alloc On growth of the worker's closure storage.
 */
[[nodiscard]] TraceSurface EvaluateTraceSurface(
    const TraceScene&     scene,
    const TraceRay&       ray,
    const TraceHit&       hit,
    const LightPathState& path,
    TraceClosureScratch&  scratch);

/**
 * @brief Evaluate only the radiance emitted at a textured light sample.
 * @param scene Captured material data.
 * @param hit Selected triangle and barycentric coordinates.
 * @param view Unit direction from the emitter to the receiver.
 * @param path Receiver path state before adding the sampled light connection.
 * @param scratch Worker scratch. Only the mask buffer may be overwritten.
 * @return Linear emitted radiance before coverage or visibility.
 * @throws std::bad_alloc On growth of the mask buffer.
 */
[[nodiscard]] glm::vec3 EvaluateTraceEmission(
    const TraceScene&     scene,
    const TraceHit&       hit,
    glm::vec3             view,
    const LightPathState& path,
    TraceClosureScratch&  scratch);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_SURFACE_H
