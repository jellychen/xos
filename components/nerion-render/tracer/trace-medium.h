/**
 * @file trace-medium.h
 * @brief Track homogeneous media along a ray and sample physical scattering events.
 */

#ifndef NXR_RENDER_TRACER_TRACE_MEDIUM_H
#define NXR_RENDER_TRACER_TRACE_MEDIUM_H

#include <glm/exponential.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <cstdint>
#include <optional>

namespace XOS::Nerion {

struct MeshStandardParameters;

namespace Detail {

struct VolumeDistribution;

/**
 * @brief Evaluate Beer-Lambert attenuation without multiplying clear channels by infinity.
 * @param extinction Combined absorption and scattering per world unit.
 * @param distance Nonnegative length of the segment in world units.
 * @return Survival probability in each channel.
 */
[[nodiscard]] inline glm::vec3 TraceTransmittance(glm::vec3 extinction, float distance) noexcept {
    if (!(extinction.x > 0 || extinction.y > 0 || extinction.z > 0)) {
        return glm::vec3{1};
    }
    if (std::isfinite(distance)) {
        return glm::exp(-extinction * distance);
    }
    return {float(extinction.x == 0), float(extinction.y == 0), float(extinction.z == 0)};
}

/**
 * @brief Accumulated coefficients of the invisible volume boundaries containing a path.
 * @details Extinction is additive. Overlapping phase functions share their first angular
 * moment, weighted by the mean scattering coefficient of each medium.
 */
struct TraceMedium {
    /**
     * @brief Total attenuation and its scattering component per world unit.
     */
    glm::vec3 extinction_{}, scattering_{};

    /**
     * @brief Sum of source radiances emitted per unit length along the current segment.
     */
    glm::vec3 emission_{};

    /**
     * @brief Count emitting objects independently of attenuation, including signed cancellation.
     */
    unsigned emitting_layers_{};

    /**
     * @brief Sum of mean scattering times the mean cosine of each participating medium.
     */
    float moment_{};

    /**
     * @brief Number of nonempty media contributing to the transport segment.
     */
    unsigned layers_{};

    /**
     * @brief Count active media with nonzero scattering, excluding absorbing boundaries.
     */
    unsigned scatter_layers_{};

    /**
     * @brief XOR of one-based draw indices carrying explicit distributions.
     */
    unsigned distribution_key_{};

    /**
     * @brief Immutable angular mixture at this collision, null for inline HG.
     */
    const VolumeDistribution* distribution_{};

    /**
     * @brief Update extinction for a transport or shadow ray crossing a null boundary.
     * @param extinction Sum of coefficients before and after this crossing.
     * @param layers Number of participating layers before and after this crossing.
     * @param change Total extinction of the object crossed.
     * @param entering True for an inward crossing.
     */
    static void CrossExtinction(
        glm::vec3& extinction,
        unsigned&  layers,
        glm::vec3  change,
        bool       entering) noexcept;

    /**
     * @brief Apply a transparent boundary crossing without changing the path depth.
     * @param material Frozen medium coefficients of the intersected object.
     * @param entering True for an inward crossing.
     * @param draw Index of the crossed object in the captured scene.
     */
    void Cross(const MeshStandardParameters& material, bool entering, unsigned draw) noexcept;

    /**
     * @brief Draw one free path from an equal mixture of the three extinction channels.
     * @param length Positive segment length, possibly infinite.
     * @param full Full-segment transmittance shared with the volume source.
     * @param random Uniform variate selecting an escape or a conditional channel distance.
     * @param throughput Path weight updated for either survival or a collision.
     * @return Distance from the segment start, or no value when the entire segment survives.
     */
    [[nodiscard]] std::optional<float>
    Sample(float length, glm::vec3 full, float random, glm::vec3& throughput) const noexcept;

    /**
     * @brief Evaluate the full mixture phase density without a surface cosine.
     * @param incoming Unit propagation direction of the incident path.
     * @param outgoing Unit propagation direction toward the next vertex or light.
     * @return Probability density per steradian.
     */
    [[nodiscard]] float Phase(glm::vec3 incoming, glm::vec3 outgoing) const noexcept;

    /**
     * @brief Importance sample the same phase distribution used by direct lighting.
     * @param incoming Unit propagation direction of the incident path.
     * @param random Independent polar and azimuthal samples in [0, 1).
     * @param state Random stream for additional Draine rejection trials.
     * @return Outgoing unit direction in world space.
     */
    [[nodiscard]] glm::vec3
    SampleDirection(glm::vec3 incoming, glm::vec2 random, std::uint32_t& state) const noexcept;
};

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_MEDIUM_H
