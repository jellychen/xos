/**
 * @file pattern.cc
 * @brief Evaluate staggered tiles, periodic distortion and typed interpolation.
 */

#include "pattern.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Derive a deterministic tint from the low 16 bits of each cell index.
 * @param column Horizontal index, already rounded toward negative infinity.
 * @param row Vertical index, already rounded toward negative infinity.
 * @return Uniform variate from a polynomial integer hash.
 */
float TileWeight(float column, float row) noexcept {
    const auto wrap = [](float cell) {
        return std::uint32_t(static_cast<int>(std::fmod(cell, 65536.f))) & 65535u;
    };
    auto id = ((wrap(row) << 16u) + wrap(column) + 1013u) & 0x7fffffffu;
    id ^= id >> 13u;
    const auto hash = 60493u * id * id * id + 19990303u * id + 1376312589u;
    return float(hash & 0x7fffffffu) * 0x1p-31f;
}

}

/**
 * @brief Compute the nearest boundary and per-tile variation in the selected row.
 * @param inputs Material colors, sizes, joint profile and row settings.
 * @param point Scaled material coordinate.
 * @return Color and mortar mask, sharing one evaluation of the grid.
 * @throws std::domain_error For degenerate rows or unrepresentable coordinates.
 */
glm::vec4 BrickPattern(const Inputs& inputs, glm::vec3 point) {
    const float height = inputs.Scalar("height", 0.25f);
    float       width  = inputs.Scalar("width", 0.5f);
    const float row    = std::floor(point.y / height);
    const auto  onRow  = [row](int period) {
        return period > 0 && std::fmod(row, float(period)) == 0;
    };
    if (onRow(inputs.Property("squashFrequency", 2))) {
        width *= inputs.Property("squash", 1.f);
    }
    if (onRow(inputs.Property("offsetFrequency", 2))) {
        point.x += width * inputs.Property("offset", 0.5f);
    }
    const float column = std::floor(point.x / width);
    if (!(height > 0 && width > 0 && std::isfinite(column) && std::isfinite(row))) {
        throw std::domain_error("Invalid brick dimensions or coordinate");
    }

    /*
     * Distance is measured on both sides of each joint. Softening ends at its boundary.
     */
    const float horizontal = point.x - column * width;
    const float vertical   = point.y - row * height;
    const float edge      = std::min({horizontal, width - horizontal, vertical, height - vertical});
    const float thickness = inputs.Scalar("joint", 0.02f);
    const float smooth    = inputs.Scalar("smoothness", 0);
    float       mask      = 0;
    if (thickness > 0 && edge < thickness) {
        mask = smooth > 0 ? glm::smoothstep(0.f, smooth, 1 - edge / thickness) : 1;
    }
    const float weight = std::clamp(TileWeight(column, row) + inputs.Scalar("bias", 0), 0.f, 1.f);
    const auto  a      = inputs.Vector("colorA", glm::vec3{0.8f});
    const auto  b      = inputs.Vector("colorB", glm::vec3{0.2f});
    const auto  mortar = inputs.Vector("mortar", glm::vec3{0});
    return {glm::mix(glm::mix(a, b, weight), mortar, mask), mask};
}

/**
 * @brief Evolve a three-channel phase vector by indexed trigonometric feedback.
 * @param inputs Scale, distortion and number of steps.
 * @param point Unscaled material coordinate.
 * @return Color and its arithmetic mean.
 */
glm::vec4 MagicPattern(const Inputs& inputs, glm::vec3 point) {
    constexpr auto  kTurn = 2 * std::numbers::pi_v<float>;
    const glm::vec3 p{
        std::fmod(point.x, kTurn), std::fmod(point.y, kTurn), std::fmod(point.z, kTurn)};
    const float frequency = inputs.Scalar("scale", 5) * 5;
    const float gain      = inputs.Scalar("distortion", 1);
    const int   depth     = inputs.Property("depth", 2);
    glm::vec3   state{
        std::sin(frequency * (p.x + p.y + p.z)),
        std::cos(frequency * (p.x - p.y + p.z)),
        -std::cos(frequency * (p.x + p.y - p.z))};

    /*
     * Each step updates exactly one component, preserving feedback from earlier steps.
     * Coefficients select the phase direction for that step.
     */
    constexpr glm::vec3 kDirections[] = {
        { 1, -1,  1},
        { 1, -1, -1},
        {-1, -1, -1},
        {-1,  1, -1},
        {-1,  1,  1},
        {-1,  1,  1},
        { 1,  1,  1},
        { 1,  1, -1},
        {-1, -1,  1},
        { 1, -1,  1}
    };
    constexpr int kDestinations[] = {1, 0, 2, 0, 1, 1, 0, 2, 0, 1};
    constexpr int kSigns[]        = {-1, 1, 1, -1, -1, -1, 1, 1, -1, -1};
    if (depth > 0) {
        state *= gain;
    }
    for (int i = 0; i < depth; ++i) {
        const auto phase        = glm::dot(state, kDirections[i]);
        const bool sine         = i == 2 || i == 4 || i == 7 || i == 9;
        state[kDestinations[i]] = gain * kSigns[i] * (sine ? std::sin(phase) : std::cos(phase));
    }
    const auto rgb = 0.5f - state * (gain == 0 ? 1.f : 0.5f / gain);
    return {rgb, (rgb.r + rgb.g + rgb.b) / 3};
}

/**
 * @brief Keep interpolation in the original domain, clamping the factor independently.
 * @param inputs Typed operands and clamp settings.
 * @return Scalar, vector or color.
 * @throws std::domain_error If the declaration supplies inputs of an inactive type.
 */
Operand MixValues(const Inputs& inputs) {
    const auto type   = inputs.Property<std::string>("dataType", "FLOAT");
    const bool scalar = type == "FLOAT", color = type == "RGBA";
    const auto left  = scalar ? "a" : color ? "colorA" : "vectorA";
    const auto right = scalar ? "b" : color ? "colorB" : "vectorB";
    inputs.Require({left, right, "factor"}, {"dataType", "clampFactor", "saturate"});
    float factor = inputs.Scalar("factor", 0.5f);
    if (inputs.Property("clampFactor", true)) {
        factor = std::clamp(factor, 0.f, 1.f);
    }
    if (scalar) {
        return std::lerp(inputs.Scalar(left, 0), inputs.Scalar(right, 0), factor);
    }
    const auto fallback = glm::vec3{color ? 0.5f : 0.f};
    auto result = glm::mix(inputs.Vector(left, fallback), inputs.Vector(right, fallback), factor);
    if (color) {
        if (inputs.Property("saturate", false)) {
            result = glm::clamp(result, 0.f, 1.f);
        }
        return Color{result.r, result.g, result.b};
    }
    return result;
}

}
