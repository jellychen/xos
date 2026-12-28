/**
 * @file numeric.cc
 * @brief Translate scalar, vector and color operators with ray-dependent inputs.
 */

#include "view-compiler.h"
#include "nodes/checker.h"
#include "scalar-math.h"

#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Form a scalar interpolation with endpoints that may themselves be programs.
 * @param compiler Destination instruction stream.
 * @param left Value at zero.
 * @param right Value at one.
 * @param t Interpolation factor.
 * @param clamp Clip the output after interpolation.
 * @return Scalar expression with shared intermediate values.
 */
SvmValue
Interpolate(SvmCompiler& compiler, SvmValue left, SvmValue right, SvmValue t, bool clamp = false) {
    const auto span = compiler.Emit(SvmOp::SUBTRACT, right, left);
    return compiler.Emit(SvmOp::MULTIPLY_ADD, t, span, left, clamp);
}

/**
 * @brief Blend one channel using the same primitives as scalar Math nodes.
 * @param compiler Destination instruction stream with constant folding.
 * @param mode Mix Color operation.
 * @param a Base channel.
 * @param b Blend channel.
 * @param t Clamped color weight or an unrestricted vector weight.
 * @param clamp Saturate the result after applying the weight.
 * @return Expression for this channel at the shading point.
 * @throws std::domain_error If the mode cannot be represented.
 */
SvmValue BlendChannel(
    SvmCompiler&     compiler,
    std::string_view mode,
    SvmValue         a,
    SvmValue         b,
    SvmValue         t,
    bool             clamp) {
    const auto inverse  = [&](SvmValue x) { return compiler.Emit(SvmOp::SUBTRACT, 1.f, x); };
    const auto multiply = [&](SvmValue x, SvmValue y) {
        return compiler.Emit(SvmOp::MULTIPLY, x, y);
    };
    const auto nonzero = [&](SvmValue x) {
        return compiler.Emit(SvmOp::ABSOLUTE, compiler.Emit(SvmOp::SIGN, x));
    };
    auto target = b;
    if (mode == "ADD" || mode == "MULTIPLY" || mode == "SUBTRACT") {
        target = compiler.Emit(MathOpcode(mode), a, b);
    } else if (mode == "SCREEN") {
        target = inverse(multiply(inverse(a), inverse(b)));
    } else if (mode == "DIVIDE") {
        /*
         * Scalar division returns zero at a zero divisor. Color division
         * preserves the base channel there, including signed HDR values.
         */
        target = compiler.Emit(SvmOp::DIVIDE, a, b);
        t      = multiply(t, nonzero(b));
    } else if (mode == "DIFFERENCE") {
        target = compiler.Emit(SvmOp::ABSOLUTE, compiler.Emit(SvmOp::SUBTRACT, a, b));
    } else if (mode == "DARKEN" || mode == "LIGHTEN") {
        target = compiler.Emit(mode == "DARKEN" ? SvmOp::MINIMUM : SvmOp::MAXIMUM, a, b);
    } else if (mode == "OVERLAY") {
        const auto low  = multiply(2.f, multiply(a, b));
        const auto high = inverse(multiply(2.f, multiply(inverse(a), inverse(b))));
        target = Interpolate(compiler, high, low, compiler.Emit(SvmOp::LESS_THAN, a, 0.5f));
    } else if (mode == "DODGE" || mode == "BURN") {
        /*
         * Here the weight changes the denominator. Mixing two endpoint
         * colors would give a different result for intermediate weights.
         */
        const bool dodge       = mode == "DODGE";
        const auto denominator = dodge ? inverse(multiply(t, b)) : Interpolate(compiler, 1.f, b, t);
        const auto positive    = compiler.Emit(SvmOp::GREATER_THAN, denominator, 0.f);
        const auto ratio       = compiler.Emit(SvmOp::DIVIDE, dodge ? a : inverse(a), denominator);
        if (!dodge) {
            return multiply(positive, compiler.Emit(SvmOp::SUBTRACT, 1.f, ratio, 0.f, true));
        }
        const auto limited = compiler.Emit(SvmOp::MINIMUM, ratio, 1.f);
        const auto value   = Interpolate(compiler, 1.f, limited, positive);
        return compiler.Emit(SvmOp::MULTIPLY, nonzero(a), value, 0.f, clamp);
    } else if (mode == "SOFT_LIGHT" || mode == "LINEAR_LIGHT") {
        const auto shift = compiler.Emit(SvmOp::MULTIPLY_ADD, 2.f, b, -1.f);
        const auto gain  = mode == "SOFT_LIGHT" ? multiply(a, inverse(a)) : SvmValue{1.f};
        target           = compiler.Emit(SvmOp::MULTIPLY_ADD, gain, shift, a);
    } else if (mode == "EXCLUSION") {
        const auto sum   = compiler.Emit(SvmOp::ADD, a, b);
        const auto delta = compiler.Emit(SvmOp::MULTIPLY_ADD, -2.f, multiply(a, b), sum);
        target           = compiler.Emit(SvmOp::MAXIMUM, 0.f, delta);
    } else if (mode != "MIX") {
        throw std::domain_error("unsupported dynamic blend " + std::string{mode});
    }
    return Interpolate(compiler, a, target, t, clamp);
}

/**
 * @brief Combine HSV components without encoding hue as a discontinuous angle.
 * @param compiler Destination instruction stream.
 * @param mode Hue, saturation, value or color selection.
 * @param a Base linear RGB.
 * @param b Source linear RGB.
 * @param t Clamped blend factor.
 * @param clamp Saturate final channels.
 * @return Three channels sharing peak, chroma and weight expressions.
 * @throws std::domain_error If instruction storage is exhausted.
 */
SvmChannels BlendHsv(
    SvmCompiler&       compiler,
    std::string_view   mode,
    const SvmChannels& a,
    const SvmChannels& b,
    SvmValue           t,
    bool               clamp) {
    const auto peak = [&](const SvmChannels& rgb, SvmOp op) {
        return compiler.Emit(op, compiler.Emit(op, rgb[0], rgb[1]), rgb[2]);
    };
    const auto saturation = [&](SvmValue high, SvmValue span) {
        return compiler.Emit(SvmOp::DIVIDE, span, compiler.Emit(SvmOp::MAXIMUM, high, 0.f));
    };
    const auto left    = peak(a, SvmOp::MAXIMUM);
    const auto right   = peak(b, SvmOp::MAXIMUM);
    const auto first   = compiler.Emit(SvmOp::SUBTRACT, left, peak(a, SvmOp::MINIMUM));
    const auto second  = compiler.Emit(SvmOp::SUBTRACT, right, peak(b, SvmOp::MINIMUM));
    const auto base    = saturation(left, first);
    const auto source  = saturation(right, second);
    const bool replace = mode == "HUE" || mode == "COLOR";
    const auto value   = mode == "VALUE" ? Interpolate(compiler, left, right, t) : left;
    auto       amount  = mode == "COLOR" ? source : base;
    if (replace || mode == "SATURATION") {
        /*
         * A gray source has no hue. A gray base has no hue to saturate.
         * Disable just that contribution, preserving the remaining channels.
         */
        const auto valid = compiler.Emit(SvmOp::GREATER_THAN, replace ? source : base, 0.f);
        t                = compiler.Emit(SvmOp::MULTIPLY, t, valid);
        if (!replace) {
            amount = Interpolate(compiler, base, source, t);
        }
    }
    const auto  chroma = compiler.Emit(SvmOp::MULTIPLY, value, amount);
    const auto  high   = replace ? right : left;
    const auto  span   = replace ? second : first;
    SvmChannels result;
    /*
     * Each channel's deficit relative to the peak, divided by the
     * chroma, is invariant under changes to saturation and value.
     * Protected division returns zero on the achromatic axis.
     */
    for (unsigned i = 0; i < 3; ++i) {
        const auto delta = compiler.Emit(SvmOp::SUBTRACT, replace ? b[i] : a[i], high);
        const auto hue   = compiler.Emit(SvmOp::DIVIDE, delta, span);
        const auto rgb = compiler.Emit(SvmOp::MULTIPLY_ADD, chroma, hue, value, clamp && !replace);
        result[i]      = replace ? Interpolate(compiler, a[i], rgb, t, clamp) : rgb;
    }
    return result;
}

/**
 * @brief Shape a normalized coordinate with a cubic or quintic polynomial.
 * @param compiler Destination instruction stream.
 * @param t Normalized position.
 * @param mode Interpolation selector supplied by the node.
 * @return Remapped coordinate or the original linear value.
 */
SvmValue Shape(SvmCompiler& compiler, SvmValue t, std::string_view mode) {
    if (mode == "SMOOTH") {
        const auto slope = compiler.Emit(SvmOp::MULTIPLY_ADD, t, -2.f, 3.f);
        return compiler.Emit(SvmOp::MULTIPLY, compiler.Emit(SvmOp::MULTIPLY, t, t), slope);
    }
    if (mode == "SMOOTHER") {
        const auto slope = compiler.Emit(SvmOp::MULTIPLY_ADD, t, 6.f, -15.f);
        const auto curve = compiler.Emit(SvmOp::MULTIPLY_ADD, t, slope, 10.f);
        const auto cube  = compiler.Emit(SvmOp::MULTIPLY, t, compiler.Emit(SvmOp::MULTIPLY, t, t));
        return compiler.Emit(SvmOp::MULTIPLY, cube, curve);
    }
    return t;
}

/**
 * @brief Compute the common intensity of a Gradient Texture's factor and color.
 * @param compiler Destination instruction stream with constant folding.
 * @param position Texture coordinates before projection.
 * @param shape Gradient profile validated by the node catalog.
 * @return Unit intensity for all output channels.
 * @throws std::domain_error If the instruction stream exceeds its address range.
 */
SvmValue Gradient(SvmCompiler& compiler, const SvmChannels& position, std::string_view shape) {
    if (shape == "RADIAL") {
        const auto angle = compiler.Emit(SvmOp::ARCTAN2, position[1], position[0]);
        const auto turns = compiler.Emit(SvmOp::DIVIDE, angle, 2.f * std::numbers::pi_v<float>);
        return compiler.Emit(SvmOp::ADD, turns, 0.5f, 0.f, true);
    }
    if (shape == "DIAGONAL") {
        const auto sum = compiler.Emit(SvmOp::ADD, position[0], position[1]);
        return compiler.Emit(SvmOp::MULTIPLY, sum, 0.5f, 0.f, true);
    }
    if (shape == "SPHERICAL" || shape == "QUADRATIC_SPHERE") {
        /*
         * Match the UV evaluator's inward bias so a normalized direction
         * stays black despite rounding in its reconstructed length.
         */
        const auto length = compiler.Vector("LENGTH", position, {}, {}, 0.f)[0];
        const auto radius = compiler.Emit(SvmOp::SUBTRACT, 0.999999f, length, 0.f, true);
        return shape == "SPHERICAL" ? radius : compiler.Emit(SvmOp::MULTIPLY, radius, radius);
    }
    const auto x = compiler.Emit(SvmOp::ADD, position[0], 0.f, 0.f, true);
    if (shape == "EASING") {
        return Shape(compiler, x, "SMOOTH");
    }
    return shape == "QUADRATIC" ? compiler.Emit(SvmOp::MULTIPLY, x, x) : x;
}

}

/**
 * @brief Build piecewise color and alpha expressions sharing the same segment weights.
 * @param index Dense output index.
 * @param inputs Ordered ramp stops and interpolation mode.
 * @param factor Dynamic position along the ramp.
 * @throws std::domain_error For an unrepresentable arithmetic operation.
 */
void ViewCompiler::Ramp(std::size_t index, const Inputs& inputs, SvmValue factor) {
    const auto& node = inputs.node_;
    if (!node.ramp_) {
        const auto t              = compiler_.Emit(SvmOp::ADD, factor, 0.f, 0.f, true);
        values_[{index, "color"}] = {t, t, t};
        values_[{index, "alpha"}] = {1.f, 1.f, 1.f};
        return;
    }
    const auto              mode  = inputs.Property<std::string>("interpolation", "LINEAR");
    const auto&             stops = *node.ramp_;
    const auto&             first = stops.front().color_;
    std::array<SvmValue, 4> output{first.r_, first.g_, first.b_, first.a_};

    /*
     * Each saturated interval contributes its endpoint difference. The sum
     * extends the first and last colors outside the authored range.
     */
    for (std::size_t i = 1; i < stops.size(); ++i) {
        const auto& left  = stops[i - 1];
        const auto& right = stops[i];
        SvmValue    weight;
        if (mode == "CONSTANT") {
            weight = compiler_.Emit(
                SvmOp::SUBTRACT, 1.f, compiler_.Emit(SvmOp::LESS_THAN, factor, right.position_));
        } else {
            const auto offset = compiler_.Emit(SvmOp::SUBTRACT, factor, left.position_);
            const auto t =
                compiler_.Emit(SvmOp::DIVIDE, offset, right.position_ - left.position_, 0.f, true);
            weight = Shape(compiler_, t, mode);
        }
        const auto&      a = left.color_;
        const auto&      b = right.color_;
        const std::array delta{b.r_ - a.r_, b.g_ - a.g_, b.b_ - a.b_, b.a_ - a.a_};
        for (unsigned channel = 0; channel < 4; ++channel) {
            output[channel] =
                compiler_.Emit(SvmOp::MULTIPLY_ADD, weight, delta[channel], output[channel]);
        }
    }
    values_[{index, "color"}] = {output[0], output[1], output[2]};
    values_[{index, "alpha"}].fill(output[3]);
}

/**
 * @brief Resolve mixed literal and dynamic inputs before lowering numeric nodes.
 * @param index Dense node index.
 * @param inputs Current node with earlier folded values.
 * @param fields Per-hit scalar expressions combining texture and path operands.
 * @return True when this node emits deferred expressions.
 * @throws std::domain_error When a required input has no representation at a path vertex.
 */
bool ViewCompiler::Numeric(
    std::size_t                           index,
    const Inputs&                         inputs,
    const std::map<ShaderLink, SvmValue>& fields) {
    const auto& node = inputs.node_;
    const auto& type = node.type_;

    /*
     * Resolve a link in the native domain of its destination. Literal sockets
     * never allocate a lane. Separated channels retain the upstream address.
     */
    const auto scalar = [&](std::string_view name, float fallback = 0.f) -> SvmValue {
        const auto link = node.links_.find(name);
        if (link != node.links_.end()) {
            if (const auto field = fields.find(link->second); field != fields.end()) {
                return field->second;
            }
            if (Deferred(link->second)) {
                return Scalar(link->second);
            }
        }
        return inputs.Scalar(name, fallback);
    };
    const auto channels = [&](std::string_view name, float fallback = 0.5f) -> SvmChannels {
        const auto link = node.links_.find(name);
        if (link != node.links_.end() && Deferred(link->second)) {
            return Read(link->second);
        }
        const auto v = inputs.Vector(name, glm::vec3{fallback});
        return {v.x, v.y, v.z};
    };
    const auto limit = [&](SvmValue value) {
        return compiler_.Emit(SvmOp::ADD, value, 0.f, 0.f, true);
    };
    const auto coordinates = [&]() -> SvmChannels {
        if (node.links_.contains("vector") || node.inputs_.contains("vector")) {
            return channels("vector", 0.f);
        }
        return {compiler_.Emit(SvmOp::GEOMETRY, 25.f), compiler_.Emit(SvmOp::GEOMETRY, 26.f), 0.f};
    };
    if (type == "gradient") {
        const auto factor =
            Gradient(compiler_, coordinates(), inputs.Property<std::string>("shape", "LINEAR"));
        values_[{index, "value"}].fill(factor);
        if (node.needs_color_) {
            values_[{index, "color"}].fill(factor);
        }
    } else if (type == "checker") {
        /*
         * Share one parity expression between Fac and RGB.
         * Taking the absolute value keeps parity invariant at negative cells.
         */
        const auto vector = coordinates();
        const auto scale  = scalar("scale", 5.f);
        const auto cell   = [&](SvmValue x) {
            const auto scaled = compiler_.Emit(SvmOp::MULTIPLY, x, scale);
            const auto biased = compiler_.Emit(SvmOp::ADD, scaled, kCheckerBias);
            return compiler_.Emit(
                SvmOp::FLOOR, compiler_.Emit(SvmOp::MULTIPLY, biased, kCheckerShrink));
        };
        auto total = compiler_.Emit(SvmOp::ADD, cell(vector[0]), cell(vector[1]));
        if (vector[2] != SvmValue{0.f}) {
            total = compiler_.Emit(SvmOp::ADD, total, cell(vector[2]));
        }
        const auto odd = compiler_.Emit(SvmOp::MODULO, compiler_.Emit(SvmOp::ABSOLUTE, total), 2.f);
        values_[{index, "value"}].fill(odd);
        if (node.needs_color_) {
            const auto a     = channels("colorA", 0.8f);
            const auto b     = channels("colorB", 0.2f);
            auto&      color = values_[{index, "color"}];
            for (unsigned lane = 0; lane < 3; ++lane) {
                color[lane] = Interpolate(compiler_, b[lane], a[lane], odd);
            }
        }
    } else if (type == "math") {
        const auto op    = MathOpcode(inputs.Property<std::string>("operation", "ADD"));
        const auto arity = MathArity(op);
        const auto a     = scalar("value", 0.5f);
        const auto b     = arity >= 2 ? scalar("b", 0.5f) : SvmValue{0.f};
        const auto c     = arity == 3 ? scalar("c", 0.5f) : SvmValue{0.f};
        values_[{index, "value"}].fill(
            compiler_.Emit(op, a, b, c, inputs.Property("saturate", false)));
    } else if (type == "vectorMath") {
        const auto op      = inputs.Property<std::string>("operation", "ADD");
        const auto a       = channels("vector", 0.f);
        const auto b       = channels("vectorB", 0.f);
        const auto c       = channels("vectorC", 0.f);
        const bool numeric = op == "DOT_PRODUCT" || op == "LENGTH" || op == "DISTANCE";
        values_[{index, numeric ? "value" : "vector"}] =
            compiler_.Vector(op, a, b, c, scalar("scale", 1.f));
    } else if (type == "clamp") {
        auto low  = scalar("min");
        auto high = scalar("max", 1.f);
        if (inputs.Property<std::string>("limits", "MINMAX") == "RANGE") {
            const auto sorted = compiler_.Emit(SvmOp::MINIMUM, low, high);
            high              = compiler_.Emit(SvmOp::MAXIMUM, low, high);
            low               = sorted;
        }
        const auto base = compiler_.Emit(SvmOp::MAXIMUM, scalar("value", 1.f), low);
        values_[{index, "value"}].fill(compiler_.Emit(SvmOp::MINIMUM, base, high));
    } else if (type == "mapRange") {
        const auto mode   = inputs.Property<std::string>("interpolation", "LINEAR");
        const auto begin  = scalar("fromMin");
        const auto delta  = compiler_.Emit(SvmOp::SUBTRACT, scalar("value"), begin);
        const auto length = compiler_.Emit(SvmOp::SUBTRACT, scalar("fromMax", 1.f), begin);
        const bool clamp  = inputs.Property("saturate", true) || mode != "LINEAR";
        const auto t      = compiler_.Emit(SvmOp::DIVIDE, delta, length, 0.f, clamp);
        values_[{index, "value"}].fill(Interpolate(
            compiler_, scalar("toMin"), scalar("toMax", 1.f), Shape(compiler_, t, mode)));
    } else if (type == "squeeze") {
        const auto delta = compiler_.Emit(SvmOp::SUBTRACT, scalar("center"), scalar("value"));
        const auto power = compiler_.Emit(SvmOp::MULTIPLY, delta, scalar("width", 1.f));
        const auto base  = compiler_.Emit(SvmOp::ADD, compiler_.Emit(SvmOp::EXPONENT, power), 1.f);
        values_[{index, "value"}].fill(compiler_.Emit(SvmOp::DIVIDE, 1.f, base));
    } else if (type == "mix" || type == "mixColor") {
        const auto domain =
            inputs.Property<std::string>("dataType", type == "mix" ? "FLOAT" : "RGBA");
        const auto mode   = inputs.Property<std::string>("mode", "MIX");
        auto       factor = scalar("factor", 0.5f);
        if (inputs.Property("clampFactor", true)) {
            factor = limit(factor);
        }
        if (domain == "FLOAT") {
            values_[{index, "value"}].fill(
                Interpolate(compiler_, scalar("a"), scalar("b"), factor));
            return true;
        }
        const bool rgb    = domain == "RGBA";
        const auto a      = rgb ? channels("colorA") : channels("vectorA", 0.f);
        const auto b      = rgb ? channels("colorB") : channels("vectorB", 0.f);
        auto&      result = values_[{index, rgb ? "color" : "vector"}];
        const bool clamp  = rgb && inputs.Property("saturate", false);
        if (mode == "HUE" || mode == "SATURATION" || mode == "COLOR" || mode == "VALUE") {
            result = BlendHsv(compiler_, mode, a, b, factor, clamp);
        } else {
            for (unsigned i = 0; i < 3; ++i) {
                result[i] = BlendChannel(compiler_, mode, a[i], b[i], factor, clamp);
            }
        }
    } else if (type == "colorRamp") {
        Ramp(index, inputs, scalar("factor", 0.5f));
    } else if (type == "combineColor" || type == "combine") {
        if (type == "combineColor") {
            values_[{index, "color"}] = {scalar("red"), scalar("green"), scalar("blue")};
        } else {
            values_[{index, "vector"}] = {scalar("x"), scalar("y"), scalar("z")};
        }
    } else if (type == "separateColor" || type == "separate") {
        const bool rgb = type == "separateColor";
        const auto v   = rgb ? channels("color") : channels("vector", 0.f);
        values_[{index, rgb ? "red" : "x"}].fill(v[0]);
        values_[{index, rgb ? "green" : "y"}].fill(v[1]);
        values_[{index, rgb ? "blue" : "z"}].fill(v[2]);
    } else if (type == "luminance") {
        /*
         * RGB to BW receives a color even when its input socket is wired
         * to a vector. Implicit vector-to-float conversion averages axes.
         */
        const auto rgb = channels("color");
        const auto red = compiler_.Emit(SvmOp::MULTIPLY, rgb[0], 0.2126f);
        const auto rg  = compiler_.Emit(SvmOp::MULTIPLY_ADD, rgb[1], 0.7152f, red);
        values_[{index, "value"}].fill(compiler_.Emit(SvmOp::MULTIPLY_ADD, rgb[2], 0.0722f, rg));
    } else if (type == "invert") {
        const auto v      = channels("color");
        const auto t      = limit(scalar("factor", 1.f));
        auto&      result = values_[{index, "color"}];
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = Interpolate(compiler_, v[i], compiler_.Emit(SvmOp::SUBTRACT, 1.f, v[i]), t);
        }
    } else if (type == "brightnessContrast") {
        const auto v        = channels("color");
        const auto contrast = scalar("contrast");
        const auto slope    = compiler_.Emit(SvmOp::ADD, 1.f, contrast);
        const auto bias =
            compiler_.Emit(SvmOp::MULTIPLY_ADD, contrast, -0.5f, scalar("brightness"));
        auto& result = values_[{index, "color"}];
        for (unsigned i = 0; i < 3; ++i) {
            const auto scaled = compiler_.Emit(SvmOp::MULTIPLY_ADD, v[i], slope, bias);
            result[i]         = compiler_.Emit(SvmOp::MAXIMUM, scaled, 0.f);
        }
    } else {
        return ColorAdjustment(index, inputs) || SpatialNodes(index, inputs);
    }
    return true;
}

}
