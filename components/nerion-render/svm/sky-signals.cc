/**
 * @file sky-signals.cc
 * @brief Compile analytic daylight into the existing scalar surface instruction set.
 */

#include "view-compiler.h"
#include "nodes/preetham-sky.h"

#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Evaluate the three Perez distributions with shared incident and solar angles.
 * @param compiler Virtual instruction stream for the current material.
 * @param sky Frozen fit in luminance and chromaticity order.
 * @param theta Zenith angle in radians before horizon clipping.
 * @param gamma Angle between the original direction and the sun in radians.
 * @return Luminance Y followed by chromaticities x and y.
 * @throws std::domain_error If a constant is nonfinite or the program cannot be represented.
 */
SvmChannels
PerezChannels(SvmCompiler& compiler, const PreethamSky& sky, SvmValue theta, SvmValue gamma) {
    /*
     * Only the denominator of the horizon term needs the clipped zenith.
     * The angular separation still distinguishes directions below the horizon.
     */
    constexpr float kHorizon = std::numbers::pi_v<float> / 2.f - 0.001f;
    const auto      zenith =
        compiler.Emit(SvmOp::COSINE, compiler.Emit(SvmOp::MINIMUM, theta, kHorizon));
    const auto  cosine  = compiler.Emit(SvmOp::COSINE, gamma);
    const auto  squared = compiler.Emit(SvmOp::MULTIPLY, cosine, cosine);
    SvmChannels result;
    for (unsigned i = 0; i < result.size(); ++i) {
        const auto slope   = compiler.Emit(SvmOp::DIVIDE, sky.b_[i], zenith);
        const auto decay   = compiler.Emit(SvmOp::MULTIPLY, sky.d_[i], gamma);
        const auto horizon = compiler.Emit(
            SvmOp::MULTIPLY_ADD, sky.a_[i], compiler.Emit(SvmOp::EXPONENT, slope), 1.f);
        const auto halo = compiler.Emit(
            SvmOp::MULTIPLY_ADD, sky.c_[i], compiler.Emit(SvmOp::EXPONENT, decay), 1.f);
        const auto scatter      = compiler.Emit(SvmOp::MULTIPLY_ADD, sky.e_[i], squared, halo);
        const auto distribution = compiler.Emit(SvmOp::MULTIPLY, horizon, scatter);
        result[i]               = compiler.Emit(SvmOp::MULTIPLY, sky.scale_[i], distribution);
    }
    return result;
}

}  // namespace

/**
 * @brief Compile a sky sample in the Z-up texture frame at the current surface point.
 * @param node Frozen sky fit and optional explicit direction.
 * @param forward Use raster angles and preserve negative linear RGB components.
 * @return Per-channel operands for downstream shading and material arithmetic.
 * @throws std::domain_error For an absent sky fit or unsupported dynamic input.
 */
SvmChannels ViewCompiler::SkyTexture(const ShaderNode& node, bool forward) {
    if (!node.sky_) {
        throw std::domain_error("missing sky distribution");
    }
    const auto& sky       = *node.sky_;
    const auto  source    = node.links_.find("vector");
    const auto  direction = source == node.links_.end() ? Generated() : Read(source->second);

    /*
     * Mesh coordinates and authored vectors need not have unit length.
     * Paths use the clamped Z component directly. Rasterization measures
     * elevation relative to the horizontal projection of the full vector.
     */
    constexpr float kHalfPi = std::numbers::pi_v<float> / 2.f;
    SvmValue        theta, phi;
    if (forward) {
        const auto xx     = compiler_.Emit(SvmOp::MULTIPLY, direction[0], direction[0]);
        const auto radius = compiler_.Emit(
            SvmOp::SQRT, compiler_.Emit(SvmOp::MULTIPLY_ADD, direction[1], direction[1], xx));
        const auto elevation = compiler_.Emit(SvmOp::ARCTAN2, direction[2], radius);
        theta                = compiler_.Emit(SvmOp::SUBTRACT, kHalfPi, elevation);
        phi                  = compiler_.Emit(SvmOp::ARCTAN2, direction[0], direction[1]);
    } else {
        theta              = compiler_.Emit(SvmOp::ARCCOSINE, direction[2]);
        const auto azimuth = compiler_.Emit(SvmOp::ARCTAN2, direction[1], direction[0]);
        phi                = compiler_.Emit(SvmOp::SUBTRACT, kHalfPi, azimuth);
    }
    const auto delta = compiler_.Emit(SvmOp::SUBTRACT, sky.sun_angles_.z, phi);
    const auto radial =
        compiler_.Emit(SvmOp::MULTIPLY, compiler_.Emit(SvmOp::SINE, theta), sky.sun_angles_.x);
    const auto axial =
        compiler_.Emit(SvmOp::MULTIPLY, compiler_.Emit(SvmOp::COSINE, theta), sky.sun_angles_.y);
    const auto separation =
        compiler_.Emit(SvmOp::MULTIPLY_ADD, radial, compiler_.Emit(SvmOp::COSINE, delta), axial);
    const auto gamma             = compiler_.Emit(SvmOp::ARCCOSINE, separation);
    const auto [luminance, x, y] = PerezChannels(compiler_, sky, theta, gamma);

    /*
     * Protected division makes X and Z zero at y = 0 while retaining Y.
     * Clamp negative display primaries only for path shading, after the
     * complete XYZ conversion. Both paths retain HDR values above one.
     */
    const auto z = compiler_.Emit(SvmOp::SUBTRACT, compiler_.Emit(SvmOp::SUBTRACT, 1.f, x), y);
    const auto component = [&](SvmValue value) {
        return compiler_.Emit(SvmOp::MULTIPLY, compiler_.Emit(SvmOp::DIVIDE, value, y), luminance);
    };
    const SvmChannels xyz{component(x), luminance, component(z)};
    SvmChannels       rgb;
    for (unsigned i = 0; i < rgb.size(); ++i) {
        const auto& row = Preetham::kRgbRows[i];
        const auto  channel =
            compiler_.Vector("DOT_PRODUCT", xyz, {row.x, row.y, row.z}, {}, 0.f)[0];
        rgb[i] = forward ? channel : compiler_.Emit(SvmOp::MAXIMUM, channel, 0.f);
    }
    return rgb;
}

}  // namespace XOS::Nerion::Detail
