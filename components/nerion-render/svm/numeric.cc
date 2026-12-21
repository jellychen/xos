/**
 * @file numeric.cc
 * @brief Translate scalar, vector and color operators with ray-dependent inputs.
 */

#include "view-compiler.h"
#include "scalar-math.h"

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
    if (type == "math") {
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
        for (unsigned i = 0; i < 3; ++i) {
            auto target = b[i];
            if (mode == "ADD" || mode == "MULTIPLY" || mode == "SUBTRACT") {
                target = compiler_.Emit(MathOpcode(mode), a[i], b[i]);
            } else if (mode != "MIX") {
                throw std::domain_error("unsupported dynamic blend " + mode);
            }
            result[i] = Interpolate(compiler_, a[i], target, factor, clamp);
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
        values_[{index, "value"}].fill(Scalar(node.links_.at("color")));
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
        return false;
    }
    return true;
}

}
