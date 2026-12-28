/**
 * @file trace-medium.cc
 * @brief Sample homogeneous RGB transport and angular scattering mixtures.
 */

#include "trace-medium.h"
#include "trace-random.h"
#include "../svm/nodes/volume-distribution.h"
#include "../svm/nodes/volume-phase.h"
#include "../scene/material/standard-parameters.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <limits>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Evaluate a uniform mixture over three spectral proposals.
 * @param values Per-channel densities or probabilities.
 * @return Arithmetic mean with the scaling applied before summation.
 */
float Mean(glm::vec3 values) noexcept {
    return glm::dot(values, glm::vec3{1.f / 3.f});
}

/**
 * @brief Recover the first angular moment and exclude singular point distributions.
 * @param medium Active coefficients at a scattering event.
 * @return Signed mean cosine in the range [-0.999, 0.999].
 */
float Anisotropy(const TraceMedium& medium) noexcept {
    const float weight = Mean(medium.scattering_);
    return weight > 0 ? std::clamp(medium.moment_ / weight, -0.999f, 0.999f) : 0.f;
}

/**
 * @brief Evaluate H=(d^a-d)/(1-d) and its derivative through their removable singularity.
 * @param d Squared sine of the half-angle scaled by the refractive index term.
 * @param a Exponent determined by backscatter.
 * @return H and dH/dd for the Fournier-Forand cumulative probability and density.
 */
glm::vec2 PolarTerms(float d, float a) noexcept {
    const float offset = d - 1.f;
    if (std::abs(offset) < 0.02f) {
        const float second = a * (a - 1.f) * 0.5f;
        const float third  = second * (a - 2.f) / 3.f;
        return {1.f - a - offset * (second + third * offset), -second - 2.f * third * offset};
    }
    const float power = std::pow(d, a);
    return {(d - power) / offset, (power - 1.f - offset * (a * power / d)) / (offset * offset)};
}

/**
 * @brief Invert the Fournier-Forand CDF with finer angular resolution near the forward pole.
 * @param phase Precomputed refractive scale, exponent and quadrupole coefficient.
 * @param target Uniform cumulative probability.
 * @return One minus the scattering cosine.
 */
float PolarHeight(glm::vec4 phase, float target) noexcept {
    float low  = 0.f;
    float high = 1.f;
    for (int step = 0; step < 20; ++step) {
        const float mid    = (low + high) * 0.5f;
        const float t      = mid * mid;
        const float cosine = 1.f - 2.f * t;
        const float cdf    = t + (1.f - t) * PolarTerms(phase.x * t, phase.z).x +
                          0.125f * phase.w * cosine * (1.f - cosine * cosine);
        if (cdf < target) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return 0.5f * (low + high) * (low + high);
}

/**
 * @brief Evaluate one normalized phase before marginalizing over the mixture.
 * @param phase Analytic angular coefficients.
 * @param incoming Unit incident propagation direction.
 * @param outgoing Unit direction to the next vertex.
 * @return Directional density in inverse steradians.
 */
float LobeDensity(glm::vec4 phase, glm::vec3 incoming, glm::vec3 outgoing) noexcept {
    const float mu = glm::dot(incoming, outgoing);
    if (phase.y < 0.f) {
        if (std::abs(mu) >= 1.f || phase.z == 0.f) {
            return 0.f;
        }
        const float t = (1.f - mu) * 0.5f;
        const auto  h = PolarTerms(phase.x * t, phase.z);
        const float density =
            1.f - h.x + (1.f - t) * phase.x * h.y + phase.w * 0.25f * (3.f * mu * mu - 1.f);
        return std::max(0.f, density) / (4.f * std::numbers::pi_v<float>);
    }
    const float base   = VolumePhase(incoming, outgoing, phase.x);
    const float second = (1.f + 2.f * phase.x * phase.x) / 3.f;
    return base * ((1.f + phase.y * mu * mu) / (1.f + phase.y * second));
}

/**
 * @brief Sample one component only for generation of the continuation direction.
 * @param medium Current aggregate coefficients and optional phase list.
 * @param state Path random stream, advanced only for mixtures.
 * @return Parameters of the angular proposal.
 */
glm::vec4 ChoosePhase(const TraceMedium& medium, std::uint32_t& state) noexcept {
    if (!medium.distribution_) {
        return {Anisotropy(medium), 0.f, 0.f, 0.f};
    }
    const auto& lobes = medium.distribution_->lobes_;
    if (lobes.size() == 1) {
        return lobes.front().phase_;
    }
    float     target = Random(state);
    glm::vec4 last{};
    for (const auto& lobe : lobes) {
        if (lobe.probability_ > 0.f) {
            last = lobe.phase_;
            target -= lobe.probability_;
            if (target < 0.f) {
                break;
            }
        }
    }
    return last;
}

}  // namespace

/**
 * @brief Update the additive extinction and restore exact vacuum on the final exit.
 * @param extinction Sum of the active absorption and scattering coefficients.
 * @param layers Active count, excluding boundaries with zero extinction.
 * @param change Extinction contributed by this object.
 * @param entering True on entry, false on exit.
 */
void TraceMedium::CrossExtinction(
    glm::vec3& extinction,
    unsigned&  layers,
    glm::vec3  change,
    bool       entering) noexcept {
    if (change == glm::vec3{0}) {
        return;
    }
    if (entering) {
        extinction += change;
        ++layers;
    } else if (layers > 1) {
        extinction = glm::max(extinction - change, glm::vec3{0});
        --layers;
    } else {
        /*
         * Even a positive rounding residual would fully occlude a distant
         * light or environment when the remaining ray interval is infinite.
         */
        extinction = {};
        layers     = 0;
    }
}

/**
 * @brief Track the sum of coefficients on either side of a null boundary.
 * @param material Medium contribution of the current object.
 * @param entering True when entering the object through its outward-facing side.
 * @param draw Index of this boundary in the captured scene.
 */
void TraceMedium::Cross(
    const MeshStandardParameters& material,
    bool                          entering,
    unsigned                      draw) noexcept {
    /*
     * An emitting vacuum has no extinction to count. Track source layers
     * independently, including exact cancellation of signed contributions.
     */
    const auto source = material.volume_emission_;
    if (source != glm::vec3{}) {
        if (entering) {
            emission_ += source;
            ++emitting_layers_;
        } else if (emitting_layers_ > 1) {
            emission_ -= source;
            --emitting_layers_;
        } else {
            emission_        = {};
            emitting_layers_ = 0;
        }
    }
    const auto scatter = material.volume_scattering_;
    CrossExtinction(extinction_, layers_, material.volume_absorption_ + scatter, entering);
    if (scatter == glm::vec3{}) {
        return;
    }
    /*
     * XOR recovers the surviving distribution even for non-nested exits.
     * Count pure HG layers as well, but keep them out of the index.
     */
    if (material.volume_distribution_) {
        distribution_key_ ^= draw + 1;
    }
    const float moment = Mean(scatter) * material.volume_anisotropy_;
    if (entering) {
        ++scatter_layers_;
        scattering_ += scatter;
        moment_ += moment;
    } else if (scatter_layers_ > 1 && layers_) {
        --scatter_layers_;
        scattering_ = glm::max(scattering_ - scatter, glm::vec3{0});
        moment_ -= moment;
    } else {
        scattering_       = {};
        moment_           = 0.f;
        scatter_layers_   = 0;
        distribution_key_ = 0;
    }
}

/**
 * @brief Weight a sampled collision by its mixture density, or an escape by its discrete mass.
 * @param length Length to the next boundary, cutout, surface or ray endpoint.
 * @param full Transmittance to the end point before a collision is drawn.
 * @param random Uniform variate selecting an escape or a conditional channel distance.
 * @param throughput Spectral path gain before and after the segment.
 * @return Relative distance of a collision, or no value on escape.
 */
std::optional<float> TraceMedium::Sample(
    float      length,
    glm::vec3  full,
    float      random,
    glm::vec3& throughput) const noexcept {
    /*
     * Compact all three exponential tails into one escape interval. This
     * leaves only one event boundary for a stratified flight coordinate.
     */
    const auto event   = 1.f - full;
    float      u       = 3.f * random;
    unsigned   channel = 0;
    if (u >= event.x) {
        u -= event.x;
        ++channel;
        if (u >= event.y) {
            u -= event.y;
            ++channel;
        }
    }
    const bool  collision = channel != 2 || u < event.z;
    const float distance =
        collision ? std::min(-std::log(1.f - u) / extinction_[channel], length) : length;
    const auto  survival = collision ? TraceTransmittance(extinction_, distance) : full;
    const float density  = Mean(collision ? survival * extinction_ : survival);
    if (density > 0) {
        throughput *= (collision ? survival * scattering_ : survival) / density;
    } else {
        throughput = {};
    }
    return collision ? std::optional{distance} : std::nullopt;
}

/**
 * @brief Evaluate a phase density for the current medium and normalized directions.
 * @param incoming Incident propagation direction.
 * @param outgoing Direction toward the sampled light or next path vertex.
 * @return Directional MIS density in inverse steradians.
 */
float TraceMedium::Phase(glm::vec3 incoming, glm::vec3 outgoing) const noexcept {
    if (!distribution_) {
        return VolumePhase(incoming, outgoing, Anisotropy(*this));
    }
    float density = 0.f;
    for (const auto& lobe : distribution_->lobes_) {
        density += lobe.probability_ * LobeDensity(lobe.phase_, incoming, outgoing);
    }
    return density;
}

/**
 * @brief Invert the phase CDF in a frame aligned with the incoming ray.
 * @param incoming Incident propagation direction.
 * @param random Two uniforms for polar angle and azimuth.
 * @param state Random stream for additional Draine rejection trials.
 * @return Normalized continuation direction.
 */
glm::vec3 TraceMedium::SampleDirection(glm::vec3 incoming, glm::vec2 random, std::uint32_t& state)
    const noexcept {
    const auto phase = ChoosePhase(*this, state);
    float      cosine;
    float      sine;
    if (phase.y < 0.f) {
        if (phase.z == 0.f) {
            return incoming;
        }
        const float height = PolarHeight(phase, random.x);
        cosine             = 1.f - height;
        sine               = std::sqrt(height * (2.f - height));
    } else if (phase.x == 0.f && phase.y == 1.f) {
        cosine = std::clamp(2.f * std::sinh(std::asinh(4.f * random.x - 2.f) / 3.f), -1.f, 1.f);
        sine   = std::sqrt(1.f - cosine * cosine);
    } else {
        /*
         * Invert HG around the preferred pole to retain narrow peaks. Draine
         * uses this proposal with an even acceptance function of the cosine.
         */
        const float h = std::abs(phase.x);
        for (int trial = 0;; ++trial) {
            const float ratio = (1.f - h) / (1.f - h + 2.f * h * random.x);
            const float height =
                std::clamp(2.f * (1.f - random.x) * (1.f + h * random.x) * ratio * ratio, 0.f, 2.f);
            cosine = phase.x < 0.f ? height - 1.f : 1.f - height;
            if (phase.y == 0.f ||
                Random(state) < (1.f + phase.y * cosine * cosine) / (1.f + phase.y) ||
                trial == 95) {
                sine = std::sqrt(height * (2.f - height));
                break;
            }
            random.x = Random(state);
        }
    }
    const float azimuth   = 2.f * std::numbers::pi_v<float> * random.y;
    const auto  axis      = std::abs(incoming.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const auto  tangent   = glm::normalize(glm::cross(axis, incoming));
    const auto  bitangent = glm::cross(incoming, tangent);
    return glm::normalize(
        tangent * (sine * std::cos(azimuth)) + bitangent * (sine * std::sin(azimuth)) +
        incoming * cosine);
}

}  // namespace XOS::Nerion::Detail
