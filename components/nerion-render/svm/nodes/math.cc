/**
 * @file math.cc
 * @brief Evaluate uniform Math and Vector Math nodes once at graph publication.
 */

#include "math.h"
#include "../scalar-math.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Normalize a direction while preserving a zero input.
 * @param value Direction to normalize.
 * @return Unit vector or zero.
 */
glm::vec3 Unit(glm::vec3 value) noexcept {
    return glm::dot(value, value) > 0 ? glm::normalize(value) : glm::vec3{0};
}

/**
 * @brief Handle geometric operations and dispatch independent component arithmetic.
 * @param inputs Vector node parameters.
 * @param operation Selected operation.
 * @return A scalar for length, distance or dot product, otherwise a vector.
 * @throws std::domain_error When a varying input cannot be folded.
 */
Operand VectorMath(const Inputs& inputs, std::string_view operation) {
    inputs.Require({"vector", "vectorB", "vectorC", "scale"}, {"operation"});

    /*
     * The vector operation selects either the Value or Vector output. Resolve
     * Scale only when it participates in refraction or a scalar multiplication.
     */
    unsigned   missing = 0;
    const auto a       = inputs.Vector("vector", glm::vec3{0}, &missing);
    const auto b       = inputs.Vector("vectorB", glm::vec3{0}, &missing);
    const auto c       = inputs.Vector("vectorC", glm::vec3{0}, &missing);
    if (operation == "CROSS_PRODUCT") {
        return glm::cross(a, b);
    }
    if (operation == "PROJECT") {
        return glm::dot(b, b) > 0 ? b * (glm::dot(a, b) / glm::dot(b, b)) : glm::vec3{0};
    }
    if (operation == "REFLECT") {
        return glm::reflect(a, Unit(b));
    }
    if (operation == "REFRACT") {
        return glm::refract(a, Unit(b), inputs.Scalar("scale", 1));
    }
    if (operation == "FACEFORWARD") {
        return glm::faceforward(a, b, c);
    }
    if (operation == "DOT_PRODUCT") {
        return glm::dot(a, b);
    }
    if (operation == "DISTANCE") {
        return glm::distance(a, b);
    }
    if (operation == "LENGTH") {
        return glm::length(a);
    }
    if (operation == "SCALE") {
        return a * inputs.Scalar("scale", 1);
    }
    if (operation == "NORMALIZE") {
        return Unit(a);
    }

    /*
     * The vector catalog calls the fractional component FRACTION. All other
     * component operations have the same identifiers and domains as scalar math.
     */
    const auto channel =
        MathOpcode(operation == "FRACTION" ? std::string_view{"FRACT"} : operation);
    glm::vec3 result{0.f};
    for (unsigned i = 0; i < 3; ++i) {
        if (!(missing & (1u << i))) {
            result[i] = EvaluateScalarMath(channel, a[i], b[i], c[i]);
        }
    }
    if (missing) {
        return PartialVector{result, missing};
    }
    return result;
}

}

/**
 * @brief Fold math nodes without exposing undefined output values to a device.
 * @param inputs Validated input and property records.
 * @return Scalar or vector in the node's declared output domain.
 * @throws std::domain_error For nonfinite results or operands that require hit data.
 */
Operand EvaluateMath(const Inputs& inputs) {
    const auto operation = inputs.Property<std::string>("operation", "ADD");
    if (inputs.node_.type_ == "vectorMath") {
        auto        result = VectorMath(inputs, operation);
        const auto* vector = std::get_if<glm::vec3>(&result);
        if (const auto* partial = std::get_if<PartialVector>(&result)) {
            vector = &partial->value_;
        }
        if (vector) {
            if (std::isfinite(vector->x) && std::isfinite(vector->y) && std::isfinite(vector->z)) {
                return result;
            }
        } else if (std::isfinite(std::get<float>(result))) {
            return result;
        }
        throw std::domain_error("nonfinite vector math result");
    }
    inputs.Require({"value", "b", "c"}, {"operation", "saturate"});

    /*
     * Repeated display labels have distinct stable identifiers. Saturation
     * applies to the result after evaluating the selected scalar operation.
     */
    const float a     = inputs.Scalar("value", 0.5f);
    const float b     = inputs.Scalar("b", 0.5f);
    const float c     = inputs.Scalar("c", 0.5f);
    const float value = EvaluateScalarMath(MathOpcode(operation), a, b, c);
    if (!std::isfinite(value)) {
        throw std::domain_error("nonfinite math result");
    }
    return inputs.Property("saturate", false) ? std::clamp(value, 0.f, 1.f) : value;
}

}
