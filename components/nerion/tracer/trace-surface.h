/**
 * @file trace-surface.h
 * @brief Evaluate captured Nerion materials at triangle hits.
 */

#ifndef NXR_TRACER_TRACE_SURFACE_H
#define NXR_TRACER_TRACE_SURFACE_H

#include "trace-hit.h"
#include "trace-ray.h"
#include "trace-scene.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Material evaluation in the local scattering frame at an accepted hit.
 */
struct TraceSurface {
    /**
     * @brief World position, shading normal and oriented geometric normal.
     */
    glm::vec3 position_{}, normal_{}, geometric_{};

    /**
     * @brief Linear base reflectance, dielectric Fresnel color and emitted radiance.
     */
    glm::vec3 color_{1}, specular_{}, emission_{};

    /**
     * @brief Perceptual roughness, metallic fraction and clearcoat lobe parameters.
     */
    float     roughness_{1}, metalness_{}, coat_{}, coat_roughness_{};
    glm::vec3 coat_normal_{};
    glm::vec3 gloss_scale_{1};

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
     * @brief Authored anisotropy frame and thin-film controls for the base reflection.
     */
    glm::vec3 tangent_{};
    float     anisotropy_{}, film_{}, film_ior_{1.3f}, film_thickness_{};

    /**
     * @brief Transmission fraction, material IOR and Beer-Lambert absorption per scene unit.
     */
    float     transmission_{}, ior_{1.5f};
    glm::vec3 absorption_{};

    /**
     * @brief Zero-thickness transmission exits parallel to the entry ray in the smooth limit.
     */
    bool thin_walled_{};

    /**
     * @brief Front-face orientation and terminal unlit shading.
     */
    bool front_{}, unlit_{}, diffuse_only_{}, toon_{}, shadow_catcher_{};
};

/**
 * @brief Evaluate sidedness, clipping and texture coverage before shading the intersection.
 * @param scene Immutable trace geometry and materials.
 * @param ray World-space query whose heading determines sidedness.
 * @param hit Triangle index and barycentrics.
 * @return Retention probability in [0, 1].
 */
[[nodiscard]] float
TraceCoverage(const TraceScene& scene, const TraceRay& ray, const TraceHit& hit) noexcept;

/**
 * @brief Resolve the scattering parameters for a retained triangle intersection.
 * @param scene Immutable trace geometry and materials.
 * @param ray World-space query.
 * @param hit Accepted intersection.
 * @return Shading and scattering parameters in linear space.
 */
[[nodiscard]] TraceSurface
EvaluateTraceSurface(const TraceScene& scene, const TraceRay& ray, const TraceHit& hit) noexcept;

/**
 * @brief Evaluate only the radiance emitted at a textured light sample.
 * @param scene Captured material data.
 * @param hit Selected triangle and barycentric coordinates.
 * @return Linear emitted radiance before coverage or visibility.
 */
[[nodiscard]] glm::vec3 EvaluateTraceEmission(
    const TraceScene& scene,
    const TraceHit&   hit) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_SURFACE_H
