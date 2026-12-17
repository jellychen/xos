/**
 * @file packing.cc
 * @brief Packing for geometry primitives.
 */

#include "packing.h"

#include "base/math/vector.h"

namespace XOS::TS::Base {

/**
 * @brief Fraction -> 0..1 (including 1).
 */
static constexpr float kPackUpscale = 256. / 255.;

/**
 * @brief 0..1 -> fraction (excluding 1).
 */
static constexpr float kUnpackDownscale = 255. / 256.;

/**
 * @brief Shift right8.
 */
static constexpr float kShiftRight8 = 1. / 256.;

/**
 * @brief Inv255.
 */
static constexpr float kInv255 = 1. / 255.;

/**
 * @brief Pack factors.
 */
static constexpr glm::vec4 kPackFactors =
    glm::vec4(1.0, 256.0, 256.0 * 256.0, 256.0 * 256.0 * 256.0);

/**
 * @brief Unpack factors2.
 */
static constexpr glm::vec2 kUnpackFactors2 = glm::vec2(kUnpackDownscale, 1.0f / kPackFactors.y);

/**
 * @brief Unpack factors3.
 */
static constexpr glm::vec3 kUnpackFactors3 =
    glm::vec3(kUnpackDownscale / glm::vec2(kPackFactors.x, kPackFactors.y), 1.0 / kPackFactors.z);

/**
 * @brief Unpack factors4.
 */
static constexpr glm::vec4 kUnpackFactors4 =
    glm::vec4(kUnpackDownscale / glm::vec3(kPackFactors), 1.0f / kPackFactors.w);

/**
 * @brief Computes the rgba2Depth result for geometry.
 * @param r Radius or right operand.
 * @param g Uint8 t used for this operation.
 * @param b Second operand.
 * @param a First operand.
 * @return Rgba2Depth.
 */
float Packing::RGBA2Depth(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const auto redByte   = r / 255.0f;
    const auto greenByte = g / 255.0f;
    const auto blueByte  = b / 255.0f;
    const auto alphaByte = a / 255.0f;
    return glm::dot(glm::vec4(redByte, greenByte, blueByte, alphaByte), kUnpackFactors4);
}

}
