/**
 * @file vector-math.cc
 * @brief Lower geometric expressions into the shared material instruction stream.
 */

#include "compiler.h"
#include "scalar-math.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse scalar instructions for component operations and shared geometric terms.
 * @param operation Validated Vector Math operation.
 * @param a First operand.
 * @param b Second operand or unnormalized normal.
 * @param c Third input for wrap, multiply-add or faceforward.
 * @param scale Scalar multiplier or refraction ratio.
 * @return RGB-sized vector expression or a scalar replicated to each component.
 * @throws std::domain_error If the operation or its inputs are unsupported.
 */
SvmChannels SvmCompiler::Vector(
    std::string_view   operation,
    const SvmChannels& a,
    const SvmChannels& b,
    const SvmChannels& c,
    SvmValue           scale) {
    const auto dot = [&](const SvmChannels& lhs, const SvmChannels& rhs) {
        const auto x  = Emit(SvmOp::MULTIPLY, lhs[0], rhs[0]);
        const auto xy = Emit(SvmOp::MULTIPLY_ADD, lhs[1], rhs[1], x);
        return Emit(SvmOp::MULTIPLY_ADD, lhs[2], rhs[2], xy);
    };
    const auto scaled = [&](const SvmChannels& v, SvmValue factor) {
        SvmChannels result;
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = Emit(SvmOp::MULTIPLY, v[i], factor);
        }
        return result;
    };
    const auto unit = [&](const SvmChannels& v) {
        return scaled(v, Emit(SvmOp::INVERSE_SQRT, dot(v, v)));
    };
    SvmChannels result;
    if (operation == "DOT_PRODUCT") {
        result.fill(dot(a, b));
    } else if (operation == "LENGTH" || operation == "DISTANCE") {
        auto v = a;
        if (operation == "DISTANCE") {
            for (unsigned i = 0; i < 3; ++i) {
                v[i] = Emit(SvmOp::SUBTRACT, a[i], b[i]);
            }
        }
        result.fill(Emit(SvmOp::SQRT, dot(v, v)));
    } else if (operation == "NORMALIZE") {
        return unit(a);
    } else if (operation == "SCALE") {
        return scaled(a, scale);
    } else if (operation == "CROSS_PRODUCT") {
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
            const auto     left  = Emit(SvmOp::MULTIPLY, a[j], b[k]);
            const auto     right = Emit(SvmOp::MULTIPLY, a[k], b[j]);
            result[i]            = Emit(SvmOp::SUBTRACT, left, right);
        }
    } else if (operation == "PROJECT") {
        const auto projection = dot(a, b);
        return scaled(b, Emit(SvmOp::DIVIDE, projection, dot(b, b)));
    } else if (operation == "FACEFORWARD") {
        const auto reverse = Emit(SvmOp::LESS_THAN, dot(c, b), 0.f);
        return scaled(a, Emit(SvmOp::MULTIPLY_ADD, reverse, 2.f, -1.f));
    } else if (operation == "REFLECT" || operation == "REFRACT") {
        /*
         * Normalize the normal once. A negative discriminant suppresses
         * all three refracted components under total internal reflection.
         */
        const auto n        = unit(b);
        const auto cosine   = dot(n, a);
        auto       incident = a;
        SvmValue   projection;
        SvmValue   visible = 1.f;
        if (operation == "REFLECT") {
            projection = Emit(SvmOp::MULTIPLY, 2.f, cosine);
        } else {
            const auto sine2  = Emit(SvmOp::SUBTRACT, 1.f, Emit(SvmOp::MULTIPLY, cosine, cosine));
            const auto ratio2 = Emit(SvmOp::MULTIPLY, scale, scale);
            const auto k      = Emit(SvmOp::SUBTRACT, 1.f, Emit(SvmOp::MULTIPLY, ratio2, sine2));
            visible           = Emit(SvmOp::SUBTRACT, 1.f, Emit(SvmOp::LESS_THAN, k, 0.f));
            projection        = Emit(SvmOp::MULTIPLY_ADD, scale, cosine, Emit(SvmOp::SQRT, k));
            incident          = scaled(a, scale);
        }
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = Emit(SvmOp::SUBTRACT, incident[i], Emit(SvmOp::MULTIPLY, projection, n[i]));
        }
        if (operation == "REFRACT") {
            return scaled(result, visible);
        }
    } else {
        const auto op = MathOpcode(operation == "FRACTION" ? "FRACT" : operation);
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = Emit(op, a[i], b[i], c[i]);
        }
    }
    return result;
}

}
