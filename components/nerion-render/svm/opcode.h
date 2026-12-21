/**
 * @file opcode.h
 * @brief Scalar material operations and the packed flags shared by CPU translation stages.
 */

#ifndef NXR_NERION_RENDER_SVM_OPCODE_H
#define NXR_NERION_RENDER_SVM_OPCODE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Stable device instruction numbers followed by compiler-only input markers.
 * @details Each hardware interpreter owns its shader implementation of this layout.
 */
enum class SvmOp : unsigned {
    /**
     * @brief Preserve emitted strength before smoothing.
     */
    QUADRATIC = 1,

    /**
     * @brief Multiply strength by the current ray distance.
     */
    LINEAR = 2,

    /**
     * @brief Multiply strength by squared distance.
     */
    CONSTANT = 3,

    /**
     * @brief Sum the operands.
     */
    ADD = 4,

    /**
     * @brief Subtract the right operand.
     */
    SUBTRACT = 5,

    /**
     * @brief Multiply the operands.
     */
    MULTIPLY = 6,

    /**
     * @brief Return zero for a zero divisor.
     */
    DIVIDE = 7,

    /**
     * @brief Select the smaller value.
     */
    MINIMUM = 8,

    /**
     * @brief Select the larger value.
     */
    MAXIMUM = 9,

    /**
     * @brief Return the absolute value of the first operand.
     */
    ABSOLUTE = 10,

    /**
     * @brief Return the square root with a zero lower bound.
     */
    SQRT = 11,

    /**
     * @brief Return one when the left operand is smaller, otherwise zero.
     */
    LESS_THAN = 12,

    /**
     * @brief Return one when the left operand is larger, otherwise zero.
     */
    GREATER_THAN = 13,

    /**
     * @brief Resolve a signed Fresnel or Layer Weight control against the shading normal.
     */
    INCIDENCE = 14,

    /**
     * @brief Multiply the first two operands and add the third.
     */
    MULTIPLY_ADD = 15,

    /**
     * @brief Raise the base to a real exponent with a protected domain.
     */
    POWER = 16,

    /**
     * @brief Take the logarithm in the supplied base.
     */
    LOGARITHM = 17,

    /**
     * @brief Return the reciprocal square root of a positive input.
     */
    INVERSE_SQRT = 18,

    /**
     * @brief Compute the natural exponential.
     */
    EXPONENT = 19,

    /**
     * @brief Return the signed unit value or zero.
     */
    SIGN = 20,

    /**
     * @brief Compare within the larger of epsilon and the supplied tolerance.
     */
    COMPARE = 21,

    /**
     * @brief Blend to the minimum over the supplied smoothing width.
     */
    SMOOTH_MIN = 22,

    /**
     * @brief Blend to the maximum over the supplied smoothing width.
     */
    SMOOTH_MAX = 23,

    /**
     * @brief Round to the nearest integer with ties toward positive infinity.
     */
    ROUND = 24,

    /**
     * @brief Round toward negative infinity.
     */
    FLOOR = 25,

    /**
     * @brief Round toward positive infinity.
     */
    CEIL = 26,

    /**
     * @brief Remove the fractional part toward zero.
     */
    TRUNC = 27,

    /**
     * @brief Measure the positive offset from the floor.
     */
    FRACT = 28,

    /**
     * @brief Take the remainder with a truncated quotient.
     */
    MODULO = 29,

    /**
     * @brief Take the remainder with a floored quotient.
     */
    FLOORED_MODULO = 30,

    /**
     * @brief Wrap into the range between the third and second operands.
     */
    WRAP = 31,

    /**
     * @brief Round down to a multiple of the step.
     */
    SNAP = 32,

    /**
     * @brief Reflect the value periodically over the step.
     */
    PINGPONG = 33,

    /**
     * @brief Take the sine of an angle in radians.
     */
    SINE = 34,

    /**
     * @brief Take the cosine of an angle in radians.
     */
    COSINE = 35,

    /**
     * @brief Take the tangent of an angle in radians.
     */
    TANGENT = 36,

    /**
     * @brief Take the arcsine of the clamped input.
     */
    ARCSINE = 37,

    /**
     * @brief Take the arccosine of the clamped input.
     */
    ARCCOSINE = 38,

    /**
     * @brief Take the principal arctangent.
     */
    ARCTANGENT = 39,

    /**
     * @brief Return the angle of the supplied Y and X components.
     */
    ARCTAN2 = 40,

    /**
     * @brief Evaluate the hyperbolic sine.
     */
    SINH = 41,

    /**
     * @brief Evaluate the hyperbolic cosine.
     */
    COSH = 42,

    /**
     * @brief Evaluate the hyperbolic tangent.
     */
    TANH = 43,

    /**
     * @brief Convert degrees to radians.
     */
    RADIANS = 44,

    /**
     * @brief Convert radians to degrees.
     */
    DEGREES = 45,

    /**
     * @brief Return three independent components from a single shared instruction stream.
     */
    RGB = 46,

    /**
     * @brief Read the Light Path output selected by the first immediate.
     */
    LIGHT_PATH = 47,

    /**
     * @brief Read a spatial mix factor by its index within a closure set.
     */
    MASK = 48,

    /**
     * @brief Select view vector X, Y, Z, axial depth or eye distance by immediate index.
     */
    CAMERA = 49,

    /**
     * @brief Select a geometric component or a mesh attribute at the current hit.
     */
    GEOMETRY = 50,

    /**
     * @brief Evaluate Fresnel or Facing with the cosine supplied by the second operand.
     */
    CUSTOM_INCIDENCE = 51,

    /**
     * @brief Virtual uniform, eliminated before device instruction encoding.
     */
    OBJECT_INPUT = 52
};

/**
 * @brief Low six bits in each control word select the operation.
 */
inline constexpr unsigned kSvmOpMask = 63u;

/**
 * @brief Interpret the first operand as a lane index.
 */
inline constexpr unsigned kSvmFirst = 64u;

/**
 * @brief Interpret the second operand as a lane index.
 */
inline constexpr unsigned kSvmSecond = 128u;

/**
 * @brief Interpret the third operand as a lane index.
 */
inline constexpr unsigned kSvmThird = 256u;

/**
 * @brief Clamp the result to the unit interval before storing it.
 */
inline constexpr unsigned kSvmSaturate = 512u;

/**
 * @brief Store the destination above the opcode and all four control bits.
 */
inline constexpr unsigned kSvmDestinationShift = 10u;

}  // namespace XOS::Nerion::Detail

#endif
