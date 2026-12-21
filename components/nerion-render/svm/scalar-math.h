/**
 * @file scalar-math.h
 * @brief Share scalar operation selection and socket visibility across graph stages.
 */

#ifndef NXR_NERION_RENDER_SVM_SCALAR_MATH_H
#define NXR_NERION_RENDER_SVM_SCALAR_MATH_H

#include "opcode.h"

#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Translate a catalog operation into its device instruction.
 * @param name Stable Math node operation identifier.
 * @return Instruction selected before evaluation or translation.
 * @throws std::domain_error For identifiers outside the scalar catalog.
 */
[[nodiscard]] inline SvmOp MathOpcode(std::string_view name) {
    /*
     * Preserve the gap for incidence, which cannot be requested as arithmetic.
     */
    constexpr std::string_view kNames[] = {
        "ADD",        "SUBTRACT",   "MULTIPLY",       "DIVIDE",       "MINIMUM",   "MAXIMUM",
        "ABSOLUTE",   "SQRT",       "LESS_THAN",      "GREATER_THAN", "",          "MULTIPLY_ADD",
        "POWER",      "LOGARITHM",  "INVERSE_SQRT",   "EXPONENT",     "SIGN",      "COMPARE",
        "SMOOTH_MIN", "SMOOTH_MAX", "ROUND",          "FLOOR",        "CEIL",      "TRUNC",
        "FRACT",      "MODULO",     "FLOORED_MODULO", "WRAP",         "SNAP",      "PINGPONG",
        "SINE",       "COSINE",     "TANGENT",        "ARCSINE",      "ARCCOSINE", "ARCTANGENT",
        "ARCTAN2",    "SINH",       "COSH",           "TANH",         "RADIANS",   "DEGREES"};
    constexpr auto kFirst = static_cast<unsigned>(SvmOp::ADD);
    static_assert(kFirst + std::size(kNames) == static_cast<unsigned>(SvmOp::DEGREES) + 1);
    for (unsigned i = 0; i < std::size(kNames); ++i) {
        if (!kNames[i].empty() && kNames[i] == name) {
            return static_cast<SvmOp>(kFirst + i);
        }
    }
    throw std::domain_error("unsupported scalar operation " + std::string{name});
}

/**
 * @brief Determine the visible value sockets before dependency traversal.
 * @param op Arithmetic instruction returned by MathOpcode.
 * @return Number of participating operands in socket order.
 */
[[nodiscard]] constexpr unsigned MathArity(SvmOp op) noexcept {
    switch (op) {
    case SvmOp::MULTIPLY_ADD:
    case SvmOp::COMPARE:
    case SvmOp::SMOOTH_MIN:
    case SvmOp::SMOOTH_MAX:
    case SvmOp::WRAP:           return 3;
    case SvmOp::ADD:
    case SvmOp::SUBTRACT:
    case SvmOp::MULTIPLY:
    case SvmOp::DIVIDE:
    case SvmOp::POWER:
    case SvmOp::LOGARITHM:
    case SvmOp::MINIMUM:
    case SvmOp::MAXIMUM:
    case SvmOp::LESS_THAN:
    case SvmOp::GREATER_THAN:
    case SvmOp::MODULO:
    case SvmOp::FLOORED_MODULO:
    case SvmOp::SNAP:
    case SvmOp::PINGPONG:
    case SvmOp::ARCTAN2:        return 2;
    default:                    return 1;
    }
}

/**
 * @brief Evaluate scalar node arithmetic in the same domain for folds and path hits.
 * @param op Arithmetic instruction selected by the compiler.
 * @param a First operand.
 * @param b Second operand when present.
 * @param c Third operand when present.
 * @return Scalar value before optional clamping.
 */
[[nodiscard]] float EvaluateScalarMath(SvmOp op, float a, float b, float c) noexcept;

}

#endif
