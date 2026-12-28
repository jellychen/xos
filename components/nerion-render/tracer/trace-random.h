/**
 * @file trace-random.h
 * @brief Shared deterministic random stream for CPU path events.
 */
#ifndef NXR_RENDER_TRACER_TRACE_RANDOM_H
#define NXR_RENDER_TRACER_TRACE_RANDOM_H

#include <glm/integer.hpp>
#include <glm/vec2.hpp>

#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate both coordinates of a scrambled Sobol sequence without a lookup table.
 * @param sample Absolute sample index, including any per-path branches.
 * @param shifts Independent per-pixel offsets for the two coordinates.
 * @return Fixed-point fractions for camera, free-flight and visibility samples.
 */
inline glm::uvec2 ProceduralPair(unsigned sample, glm::uvec2 shifts) noexcept {
    /*
     * Fold the binary Pascal matrix for dimension two. Odd multipliers
     * permute the strata while preserving every power-of-two prefix.
     */
    auto row = sample;
    row ^= row >> 16u;
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    return {
        glm::bitfieldReverse(sample * 0x9e3779b9u + shifts.x),
        glm::bitfieldReverse(row * 0x85ebca6bu + shifts.y)};
}

/**
 * @brief Map a stratified square sample to a uniform disk in concentric rings.
 * @param square Coordinates in [-1, 1] on each axis.
 * @return Signed unit radius and polar angle in radians.
 */
inline glm::vec2 ConcentricDiskPolar(glm::vec2 square) noexcept {
    /*
     * Select the dominant axis before the division. Its sign folds the two
     * opposite quadrants together and the origin maps to radius zero.
     */
    const bool  horizontal = std::abs(square.x) >= std::abs(square.y);
    const float major      = horizontal ? square.x : square.y;
    const float slope      = major == 0 ? 0 : (horizontal ? square.y : square.x) / major;
    return {major, (horizontal ? slope : 2 - slope) * (std::numbers::pi_v<float> / 4)};
}

/**
 * @brief Permute a 32-bit value using the transport RNG's PCG output transform.
 * @param value Integer state or a seeded pixel identifier.
 * @return Scrambled 32-bit value.
 */
inline std::uint32_t Permute(std::uint32_t value) noexcept {
    const auto mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

/**
 * @brief Draw a uniform float from a permuted congruential stream.
 * @param state Path's evolving integer state.
 * @return Uniform value in [0, 1).
 */
inline float Random(std::uint32_t& state) noexcept {
    state = state * 747796405u + 2891336453u;
    return static_cast<float>(Permute(state) >> 8u) * 0x1p-24f;
}

}

#endif
