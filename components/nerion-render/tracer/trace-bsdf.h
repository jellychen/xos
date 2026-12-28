/**
 * @file trace-bsdf.h
 * @brief Evaluate and sample the shared surface scattering model.
 */

#ifndef NXR_RENDER_TRACER_TRACE_BSDF_H
#define NXR_RENDER_TRACER_TRACE_BSDF_H

#include "trace-surface.h"
#include "trace-scatter-sample.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate normalized diffuse and GGX reflection and return their directional PDF.
 * @param surface Material parameters and oriented normals.
 * @param view Unit direction toward the preceding path point.
 * @param light Unit direction toward the next point.
 * @param pdf Solid-angle density of the reflection sampling mixture.
 * @return Reflected BSDF multiplied by the light cosine.
 */
[[nodiscard]] glm::vec3 EvaluateTraceReflection(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           light,
    float&              pdf) noexcept;

/**
 * @brief Sample the diffuse and GGX reflection mixture.
 * @param surface Material parameters and oriented normals.
 * @param view Unit direction toward the preceding path point.
 * @param random Three independent uniform samples in [0, 1).
 * @return Reflection direction and sampled lobe, subject to evaluation below the surface.
 */
[[nodiscard]] TraceScatterSample
SampleTraceReflection(const TraceSurface& surface, glm::vec3 view, glm::vec3 random) noexcept;

/**
 * @brief Evaluate both continuous reflection and transmission for next-event sampling and MIS.
 * @param surface Material parameters and oriented normals.
 * @param view Unit direction toward the preceding path point.
 * @param outgoing Unit direction toward the next point.
 * @param pdf Combined solid-angle density. Delta events contribute no density.
 * @return BSDF multiplied by the absolute outgoing cosine.
 */
[[nodiscard]] glm::vec3 EvaluateTraceScattering(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           outgoing,
    float&              pdf) noexcept;

/**
 * @brief Sample Fresnel reflection or refraction from a dielectric surface.
 * @param surface Material parameters and oriented normals.
 * @param view Unit direction toward the preceding path point.
 * @param random Three independent uniform samples in [0, 1).
 * @param slopeSelector Independent uniform variate for Beckmann glass, ignored otherwise.
 * @return Direction and any discrete event weight, with zero direction for a rejected sample.
 */
[[nodiscard]] TraceScatterSample SampleTraceDielectric(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           random,
    float               slopeSelector) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_BSDF_H
