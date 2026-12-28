/**
 * @file color-adjustment.cc
 * @brief Lower scene-linear color adjustments and channel curves to scalar SVM instructions.
 */

#include "view-compiler.h"
#include "nodes/curve-table.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Blend curve or color results with an unrestricted weight.
 * @param compiler Destination instruction stream.
 * @param source Original channel.
 * @param adjusted Remapped channel.
 * @param factor Weight of the remapped channel.
 * @return Weighted value preserving signed and high dynamic range endpoints.
 * @throws std::domain_error For nonfinite constants or instruction exhaustion.
 */
[[nodiscard]] SvmValue
BlendAdjustment(SvmCompiler& compiler, SvmValue source, SvmValue adjusted, SvmValue factor) {
    /*
     * Explicit endpoint controls remain uniform operands, including
     * zero and one. Animate them without changing pipeline layout.
     */
    if (source.index() && source == adjusted) {
        return source;
    }
    const auto original =
        compiler.Emit(SvmOp::MULTIPLY, source, compiler.Emit(SvmOp::SUBTRACT, 1.f, factor));
    return compiler.Emit(SvmOp::MULTIPLY_ADD, adjusted, factor, original);
}

/**
 * @brief Apply gamma to positive channels and preserve signed scene-linear values.
 * @param compiler Destination instruction stream.
 * @param color RGB input channels.
 * @param gamma Exponent shared across channels.
 * @return Adjusted RGB, including white for a zero exponent.
 * @throws std::domain_error For nonfinite constants or instruction exhaustion.
 */
[[nodiscard]] SvmChannels
ApplyGamma(SvmCompiler& compiler, const SvmChannels& color, SvmValue gamma) {
    SvmChannels result;
    for (unsigned lane = 0; lane < color.size(); ++lane) {
        /*
         * Scalar producers broadcast a single register across the color.
         */
        if (lane != 0 && color[lane].index() && color[lane] == color[0]) {
            result[lane] = result[0];
            continue;
        }
        result[lane] = compiler.Emit(SvmOp::GAMMA, color[lane], gamma);
    }
    return result;
}

/**
 * @brief Rotate hue and scale saturation and brightness at the shading point.
 * @param compiler Destination instruction stream.
 * @param color Scene-linear RGB input.
 * @param hue Rotation in turns with a neutral value of one half.
 * @param saturation Relative saturation.
 * @param value Relative peak intensity.
 * @param factor Weight applied before removing negative RGB components.
 * @return Adjusted linear RGB retaining intensities above one.
 * @throws std::domain_error For nonfinite constants or instruction exhaustion.
 */
[[nodiscard]] SvmChannels AdjustHue(
    SvmCompiler&       compiler,
    const SvmChannels& color,
    SvmValue           hue,
    SvmValue           saturation,
    SvmValue           value,
    SvmValue           factor) {
    const auto& [r, g, b] = color;
    const auto rg         = compiler.Emit(SvmOp::MAXIMUM, r, g);
    const auto peak       = compiler.Emit(SvmOp::MAXIMUM, rg, b);
    const auto low        = compiler.Emit(SvmOp::MINIMUM, compiler.Emit(SvmOp::MINIMUM, r, g), b);
    const auto span       = compiler.Emit(SvmOp::SUBTRACT, peak, low);
    const auto sector     = compiler.Emit(SvmOp::HUE_SECTOR, r, g, b);
    const auto offset     = compiler.Emit(SvmOp::SUBTRACT, hue, 0.5f);
    const auto turns      = compiler.Emit(SvmOp::MULTIPLY_ADD, sector, 1.f / 6, offset);
    const auto phase      = compiler.Emit(SvmOp::MULTIPLY, compiler.Emit(SvmOp::FRACT, turns), 6.f);

    /*
     * Saturation is bounded, but intensity and the final blend weight are
     * unrestricted. Compute the common gray contribution once for all lanes.
     */
    const auto relative  = compiler.Emit(SvmOp::DIVIDE, span, peak);
    const auto sat       = compiler.Emit(SvmOp::MULTIPLY, relative, saturation, 0.f, true);
    const auto intensity = compiler.Emit(SvmOp::MULTIPLY, peak, value);
    const auto chroma    = compiler.Emit(SvmOp::MULTIPLY, sat, intensity);
    const auto gray =
        compiler.Emit(SvmOp::MULTIPLY, compiler.Emit(SvmOp::SUBTRACT, 1.f, sat), intensity);

    /*
     * The three unit RGB ramps share one wrapped phase. Red peaks at both
     * ends of the six sectors, green at sector two and blue at sector four.
     */
    constexpr std::array kChannelOps{SvmOp::HSV_RED, SvmOp::HSV_GREEN, SvmOp::HSV_BLUE};
    SvmChannels          result;
    for (unsigned lane = 0; lane < color.size(); ++lane) {
        const auto channel = compiler.Emit(kChannelOps[lane], phase, chroma, gray);
        const auto mixed   = BlendAdjustment(compiler, color[lane], channel, factor);
        result[lane]       = compiler.Emit(SvmOp::MAXIMUM, mixed, 0.f);
    }
    return result;
}

/**
 * @brief Gather one pair of adjacent samples from a composed trace mapping.
 * @param compiler Output instruction stream.
 * @param table Mapping with a common domain and two nearest-filtered rows.
 * @param slot Image index shared by all channels of the same curve.
 * @param lane Selected scalar or color component.
 * @param x Coordinate before the combined mapping.
 * @return Linear interpolation with unrestricted endpoint slopes.
 * @throws std::domain_error For unrepresentable operands or instruction exhaustion.
 */
SvmValue
TraceCurve(SvmCompiler& compiler, const CurveTable& table, float slot, unsigned lane, SvmValue x) {
    const auto relative = compiler.Emit(SvmOp::SUBTRACT, x, table.trace_grid_.x);
    auto       position = compiler.Emit(SvmOp::MULTIPLY, relative, table.trace_grid_.y);
    if (table.horizontal_) {
        position = compiler.Emit(SvmOp::MAXIMUM, position, 0.f);
        position = compiler.Emit(SvmOp::MINIMUM, position, float(CurveTable::kIntervals));
    }
    const auto floor    = compiler.Emit(SvmOp::FLOOR, position);
    const auto lower    = compiler.Emit(SvmOp::MAXIMUM, floor, 0.f);
    const auto base     = compiler.Emit(SvmOp::MINIMUM, lower, float(CurveTable::kIntervals - 1));
    const auto fraction = compiler.Emit(SvmOp::SUBTRACT, position, base);

    /*
     * For extrapolated mappings only the cell index is bounded. The original
     * fractional distance continues along the nearest pair of samples.
     */
    const auto sample = [&](float offset) {
        constexpr float kSpacing = 1.f / (CurveTable::kIntervals + 1);
        const auto      u  = compiler.Emit(SvmOp::MULTIPLY_ADD, base, kSpacing, offset * kSpacing);
        const auto      op = static_cast<SvmOp>(unsigned(SvmOp::IMAGE_RED) + lane);
        const auto      high = compiler.Emit(op, slot, u, 0.25f);
        const auto      low  = compiler.Emit(op, slot, u, 0.75f);
        return compiler.Emit(SvmOp::MULTIPLY_ADD, low, 1.f / CurveTable::kResidualScale, high);
    };
    const auto left   = sample(0.5f);
    const auto diff   = compiler.Emit(SvmOp::SUBTRACT, sample(1.5f), left);
    const auto mapped = compiler.Emit(SvmOp::MULTIPLY_ADD, diff, fraction, left);
    return compiler.Emit(SvmOp::MULTIPLY, mapped, table.trace_scale_[lane]);
}

/**
 * @brief Accumulate each linear segment's contribution over its active interval.
 * @param compiler Destination instruction stream.
 * @param node Frozen node holding ordered control points.
 * @param lane Scalar, RGB, XYZ or combined color channel.
 * @param input Incoming coordinate in the channel domain.
 * @return Remapped value with linear extension beyond both endpoints.
 * @throws std::domain_error For nonfinite constants or instruction exhaustion.
 */
[[nodiscard]] SvmValue
ApplyCurve(SvmCompiler& compiler, const ShaderNode& node, unsigned lane, SvmValue input) {
    /*
     * Empty channels are identity mappings. Configured channels always
     * contain at least two points with strictly increasing abscissas.
     */
    if (!node.curves_ || (*node.curves_)[lane].empty()) {
        return input;
    }
    const auto& points = (*node.curves_)[lane];
    SvmValue    result = points.front().y;

    /*
     * Bound only the interior sides of each interval. This keeps both tails
     * linear without subtracting large overlapping extrapolations. Only the
     * running result and the input need to survive between segments.
     */
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto& a     = points[i - 1];
        const auto& b     = points[i];
        const bool  first = i == 1;
        const bool  last  = i + 1 == points.size();
        const auto  delta = compiler.Emit(SvmOp::SUBTRACT, input, a.x);
        auto        t     = compiler.Emit(SvmOp::DIVIDE, delta, b.x - a.x, 0.f, !first && !last);
        if (first && !last) {
            t = compiler.Emit(SvmOp::MINIMUM, t, 1.f);
        } else if (!first && last) {
            t = compiler.Emit(SvmOp::MAXIMUM, t, 0.f);
        }
        result = compiler.Emit(SvmOp::MULTIPLY_ADD, t, b.y - a.y, result);
    }
    return result;
}

}

/**
 * @brief Resolve literal and dynamic inputs for color adjustments and curve nodes.
 * @param index Dense output node index.
 * @param inputs Active input bindings and previously resolved values.
 * @return True when the node was translated into the current SVM program.
 * @throws std::domain_error For unsupported operands or instruction exhaustion.
 */
bool ViewCompiler::ColorAdjustment(std::size_t index, const Inputs& inputs) {
    const auto& node = inputs.node_;
    const auto& type = node.type_;
    if (type != "gamma" && type != "hueSaturation" && type != "floatCurve" &&
        type != "colorCurve" && type != "vectorCurve") {
        return false;
    }

    /*
     * Preserve shared registers for linked controls. Other links have
     * already folded to constants in the node input table.
     */
    const auto scalar = [&](std::string_view name, float fallback = 1.f) -> SvmValue {
        const auto link = node.links_.find(name);
        if (link != node.links_.end() && Deferred(link->second)) {
            return Scalar(link->second);
        }
        return inputs.Scalar(name, fallback);
    };

    /*
     * Forward curves share one texture for all channels. The normalized
     * coordinate selects an interpolant or a signed extrapolation record.
     */
    const auto curve = [&](unsigned lane, SvmValue x) -> SvmValue {
        if (!node.curves_) {
            return x;
        }
        const auto& table = *node.curves_->table_;
        if (!forward_ && table.trace_image_) {
            if (!CurveTable::MapsTraceLane(*node.curves_, lane)) {
                return x;
            }
            if (const auto* value = std::get_if<float>(&x)) {
                return table.SampleTrace(lane, *value);
            }
            return TraceCurve(compiler_, table, ImageIndex(table.trace_image_), lane, x);
        }
        if (!forward_ || !node.curves_->Maps(lane)) {
            return ApplyCurve(compiler_, node, lane, x);
        }
        if (const auto* value = std::get_if<float>(&x)) {
            return table.Sample(lane, *value);
        }
        const auto range = table.ranges_[lane];
        const auto inv   = 1.f / (range.y - range.x);
        const auto u     = compiler_.Emit(SvmOp::MULTIPLY_ADD, x, inv, -range.x * inv);
        return compiler_.Emit(SvmOp::CURVE, ImageIndex(table.image_), u, float(lane));
    };
    if (type == "floatCurve") {
        const auto x      = scalar("value", 0.f);
        const auto mapped = curve(0, x);
        values_[{index, "value"}].fill(BlendAdjustment(compiler_, x, mapped, scalar("factor")));
        return true;
    }

    /*
     * Color and vector curves differ in their defaults and the optional
     * combined RGB mapping applied before the individual channel curves.
     */
    const bool vector   = type == "vectorCurve";
    const auto channels = [&](std::string_view name) -> SvmChannels {
        const auto link = node.links_.find(name);
        if (link != node.links_.end() && Deferred(link->second)) {
            return Read(link->second);
        }
        const auto v = inputs.Vector(name, glm::vec3{vector ? 0.f : 0.5f});
        return {v.x, v.y, v.z};
    };
    const auto source = channels(vector ? "vector" : "color");
    auto&      output = values_[{index, vector ? "vector" : "color"}];
    if (type == "gamma") {
        output = ApplyGamma(compiler_, source, scalar("gamma"));
    } else if (type == "hueSaturation") {
        output = AdjustHue(
            compiler_,
            source,
            scalar("hue", 0.5f),
            scalar("saturation"),
            scalar("value"),
            scalar("factor"));
    } else {
        const auto factor = scalar("factor");
        for (unsigned lane = 0; lane < source.size(); ++lane) {
            const auto input  = vector ? source[lane] : curve(3, source[lane]);
            const auto mapped = curve(lane, input);
            output[lane]      = BlendAdjustment(compiler_, source[lane], mapped, factor);
        }
    }
    return true;
}

}
