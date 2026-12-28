/**
 * @file program-emitter.cc
 * @brief Emit native Metal expressions for an immutable material program.
 */

#include "program-emitter.h"
#include "../../../../svm/opcode.h"

#include <array>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Emit one straight-line MSL operation with dynamic scalar parameters.
 * @param op Validated scalar operation from the material compiler.
 * @param a First register expression or uniform load.
 * @param b Second register expression or uniform load.
 * @param c Third register expression or uniform load.
 * @return Native expression containing only compiler-controlled tokens.
 * @throws std::domain_error For operations lacking a forward representation.
 */
static std::string MetalMaterialExpression(
    SvmOp              op,
    const std::string& a,
    const std::string& b,
    const std::string& c) {
    switch (op) {
    case SvmOp::ADD:          return a + " + " + b;
    case SvmOp::SUBTRACT:     return a + " - " + b;
    case SvmOp::MULTIPLY:     return a + " * " + b;
    case SvmOp::DIVIDE:       return b + " == 0.0f ? 0.0f : " + a + " / " + b;
    case SvmOp::MINIMUM:      return "min(" + a + ", " + b + ")";
    case SvmOp::MAXIMUM:      return "max(" + a + ", " + b + ")";
    case SvmOp::ABSOLUTE:     return "abs(" + a + ")";
    case SvmOp::SQRT:         return "sqrt(max(0.0f, " + a + "))";
    case SvmOp::LESS_THAN:    return "float(" + a + " < " + b + ")";
    case SvmOp::GREATER_THAN: return "float(" + a + " > " + b + ")";
    case SvmOp::INCIDENCE:    return "NxrIncidence(" + a + ", cosine, front)";
    case SvmOp::MULTIPLY_ADD: return a + " * " + b + " + " + c;
    case SvmOp::POWER:        return "NxrScalarPower(" + a + ", " + b + ")";
    case SvmOp::LOGARITHM:    return "NxrScalarLog(" + a + ", " + b + ")";
    case SvmOp::INVERSE_SQRT: return a + " > 0.0f ? rsqrt(" + a + ") : 0.0f";
    case SvmOp::EXPONENT:     return "exp(" + a + ")";
    case SvmOp::GAMMA:
        return b + " == 0.0f ? 1.0f : " + a + " > 0.0f ? pow(" + a + ", " + b + ") : " + a;
    case SvmOp::HUE_SECTOR: return "NxrHueSector(" + a + ", " + b + ", " + c + ")";
    case SvmOp::HSV_RED:    return "saturate(abs(" + a + " - 3.0f) - 1.0f) * " + b + " + " + c;
    case SvmOp::HSV_GREEN:  return "saturate(2.0f - abs(" + a + " - 2.0f)) * " + b + " + " + c;
    case SvmOp::HSV_BLUE:   return "saturate(2.0f - abs(" + a + " - 4.0f)) * " + b + " + " + c;
    case SvmOp::SIGN:       return "sign(" + a + ")";
    case SvmOp::COMPARE:
        return "float(" + a + " == " + b + " || abs(" + a + " - " + b + ") <= max(" + c +
               ", 1.192092896e-7f))";
    case SvmOp::SMOOTH_MIN: return "NxrSmoothMinimum(" + a + ", " + b + ", " + c + ")";
    case SvmOp::SMOOTH_MAX: return "-NxrSmoothMinimum(-" + a + ", -" + b + ", " + c + ")";
    case SvmOp::ROUND:      return "floor(" + a + " + 0.5f)";
    case SvmOp::FLOOR:      return "floor(" + a + ")";
    case SvmOp::CEIL:       return "ceil(" + a + ")";
    case SvmOp::TRUNC:      return "trunc(" + a + ")";
    case SvmOp::FRACT:      return "fract(" + a + ")";
    case SvmOp::MODULO:     return b + " == 0.0f ? 0.0f : fmod(" + a + ", " + b + ")";
    case SvmOp::FLOORED_MODULO:
        return b + " == 0.0f ? 0.0f : " + a + " - floor(" + a + " / " + b + ") * " + b;
    case SvmOp::WRAP:       return "NxrWrapScalar(" + a + ", " + b + ", " + c + ")";
    case SvmOp::SNAP:       return b + " == 0.0f ? 0.0f : floor(" + a + " / " + b + ") * " + b;
    case SvmOp::PINGPONG:   return "NxrReflectScalar(" + a + ", " + b + ")";
    case SvmOp::SINE:       return "sin(" + a + ")";
    case SvmOp::COSINE:     return "cos(" + a + ")";
    case SvmOp::TANGENT:    return "tan(" + a + ")";
    case SvmOp::ARCSINE:    return "asin(clamp(" + a + ", -1.0f, 1.0f))";
    case SvmOp::ARCCOSINE:  return "acos(clamp(" + a + ", -1.0f, 1.0f))";
    case SvmOp::ARCTANGENT: return "atan(" + a + ")";
    case SvmOp::ARCTAN2:
        return a + " == 0.0f && " + b + " == 0.0f ? 0.0f : atan2(" + a + ", " + b + ")";
    case SvmOp::SINH:             return "sinh(" + a + ")";
    case SvmOp::COSH:             return "cosh(" + a + ")";
    case SvmOp::TANH:             return "tanh(clamp(" + a + ", -10.0f, 10.0f))";
    case SvmOp::RADIANS:          return a + " * 0.01745329252f";
    case SvmOp::CUSTOM_INCIDENCE: return "NxrIncidence(" + a + ", " + b + ", front)";
    case SvmOp::GEOMETRY:         return "NxrReadGeometry(uint(" + a + "), " + b + ", front, hitFields)";
    case SvmOp::CAMERA:
        return "(" + a + " < 3.0f ? cameraPosition[min(uint(" + a +
               "), 2u)] / max(travel, 1e-30f) : (" + a +
               " == 3.0f ? abs(cameraPosition.z) : travel))";
    case SvmOp::LIGHT_PATH: return "(" + a + " == 8.0f ? travel : float(" + a + " == 0.0f))";
    case SvmOp::DEGREES:    return a + " * 57.29577951f";
    default:                throw std::domain_error("Unsupported Metal forward instruction");
    }
}

/**
 * @brief Translate a scalar register stream into a sequence of Metal expressions.
 * @param program Validated instructions with their final value in the last row.
 * @return Local definitions ending with the result consumed by the channel wrapper.
 * @throws std::domain_error For a non-forward instruction.
 */
std::string EmitMetalProgram(const ShaderProgram& program) {
    std::string source;

    /*
     * Every write defines a new local. Resolve all sources first because
     * the allocator can recycle a last-use input for the destination.
     */
    std::array<std::string, ShaderProgram::kLanes> lanes;
    unsigned                                       index = 0;
    std::string                                    last;
    for (const auto row : program.Rows()) {
        const auto flags   = static_cast<unsigned>(row.x);
        const auto suffix  = std::to_string(index++);
        const auto rowName = "params[" + suffix + "]";
        const auto a = flags & kSvmFirst ? lanes[static_cast<unsigned>(row.y)] : rowName + ".y";
        const auto b = flags & kSvmSecond ? lanes[static_cast<unsigned>(row.z)] : rowName + ".z";
        const auto c = flags & kSvmThird ? lanes[static_cast<unsigned>(row.w)] : rowName + ".w";
        /*
         * RGB is a terminal. Both generated paths return the three source
         * expressions before any lane can be overwritten.
         */
        if ((flags & kSvmOpMask) == static_cast<unsigned>(SvmOp::RGB)) {
            source += "    return float3(" + a + ", " + b + ", " + c + ");\n";
            return source;
        }
        const auto expression =
            MetalMaterialExpression(static_cast<SvmOp>(flags & kSvmOpMask), a, b, c);
        last = "node" + suffix;
        source += "    float " + last + " = ";
        source += flags & kSvmSaturate ? "saturate(" + expression + ")" : expression;
        source += ";\n";
        lanes[flags >> kSvmDestinationShift] = last;
    }
    source += "    float result = " + last + ";\n";
    return source;
}

/**
 * @brief Generate the shared forward interpreter cases from the specialized expression table.
 * @return Metal case labels and assignments to the interpreter result.
 * @throws std::domain_error If an arithmetic instruction has no fragment expression.
 */
std::string EmitMetalCases() {
    /*
     * Light falloff is folded by the forward compiler. The remaining opcode
     * interval includes incidence, path state and scalar arithmetic. The
     * closure wrapper owns all image instructions, including dynamic UVs
     * above HSV_BLUE, because only that wrapper receives the image table.
     */
    std::string source;
    for (unsigned op = static_cast<unsigned>(SvmOp::ADD);
         op <= static_cast<unsigned>(SvmOp::HSV_BLUE);
         ++op) {
        /*
         * The wrappers own the RGB terminal, ordinary mask fetch and
         * multi-row screen raycast. Object inputs are resolved at binding.
         */
        if (op == static_cast<unsigned>(SvmOp::RGB) || op == static_cast<unsigned>(SvmOp::MASK) ||
            op == static_cast<unsigned>(SvmOp::RAYCAST)) {
            continue;
        }
        source += "        case " + std::to_string(op) +
                  ": result = " + MetalMaterialExpression(static_cast<SvmOp>(op), "a", "b", "c") +
                  "; break;\n";
    }
    return source;
}

}  // namespace XOS::Nerion::Detail
