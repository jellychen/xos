/**
 * @file volume-coefficients.cc
 * @brief Compile uniform volume closures and their spectral angular mixtures.
 */
#include "volume-coefficients.h"
#include "inputs.h"
#include "spectrum.h"
#include "volume-distribution.h"

#include <glm/common.hpp>
#include <glm/exponential.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Encode the common density HG(g) times a normalized quadratic in the cosine.
 * @param g Henyey-Greenstein shape.
 * @param alpha Nonnegative Draine weight, zero for plain HG.
 * @return Canonical parameters including the limiting Rayleigh case.
 */
glm::vec4 Quadratic(float g, float alpha = 0.f) noexcept {
    if (std::abs(g) < 0.001f && alpha > 0.999f) {
        return {0.f, 1.f, 0.f, 0.f};
    }
    return {std::clamp(g, -0.999f, 0.999f), alpha < 0.001f ? 0.f : alpha, 0.f, 0.f};
}

/**
 * @brief Solve the Fournier-Forand backscatter constraint before uploading a material.
 * @param ior Relative index of refraction.
 * @param fraction Backward hemisphere probability.
 * @return Scale of the squared half-angle, type tag, exponent and quadrupole coefficient.
 * @throws std::domain_error When the angular scale cannot be represented on the device.
 */
glm::vec4 FournierForand(double ior, double fraction) {
    /*
     * q scales the half-angle variable. At ninety degrees its value
     * reduces to d and the backscatter constraint gives the exponent.
     */
    const double n = std::max(ior - 1.0, 0.001);
    const double q = (4.0 / 3.0) / (n * n);
    const double d = q * 0.5;
    const double b = 2.0 * std::min(std::abs(fraction), 0.499);
    /*
     * At d=1 the logarithmic quotient tends to b. At q=1 the power
     * difference quotient tends to the exponent. Both occur for valid IORs.
     */
    const double exponent   = d == 1.0 ? b : std::log1p(b * (d - 1.0)) / std::log(d);
    const double correction = q == 1.0 ? exponent : std::expm1(exponent * std::log(q)) / (q - 1.0);
    if (!std::isnormal(float(q)) || !std::isfinite(correction)) {
        throw std::domain_error("Fournier-Forand coefficients exceed the device range");
    }
    return {float(q), -1.f, float(exponent), float(correction)};
}

/**
 * @brief Fit the angular distribution for polydisperse water droplets.
 * @details Jendersie and d'Eon, An Approximate Mie Scattering Function for Fog and
 * Cloud Rendering, supplemental equations 7-22. Evaluate only when a material changes.
 * @param diameter Droplet diameter in micrometers.
 * @return HG shape, Draine shape, quadratic coefficient and Draine probability.
 */
glm::vec4 DropletFit(double diameter) noexcept {
    /*
     * The outer fits use diameter directly. Only the intermediate
     * regimes require log(d) or log(log(d)), both on positive domains.
     */
    const double d = std::max(0.0, diameter);
    if (d >= 5.0) {
        return {
            std::exp(-0.0990567 / (d - 1.67154)),
            std::exp(-0.428934 - 2.20679 / (d + 3.91029)),
            std::exp(3.62489 - 8.29288 / (d + 5.52825)),
            std::exp(-0.665888 - 0.599085 / (d - 0.641583))};
    }
    if (d <= 0.1) {
        return {
            13.8 * d * d,
            d * (1.1456 * std::sin(9.29044 * d)),
            250.0,
            0.252977 - 312.983 * std::pow(d, 4.3)};
    }
    const double x = std::log(d);
    if (d >= 1.5) {
        const double y    = std::log(x);
        const double wave = std::cos(5.68947 * (y - 0.0292149));
        return {
            0.940256 + 0.0604931 * y,
            0.500411 - 0.081287 / (1.27551 + std::tan(x) - 2.0 * x),
            6.31675 + 7.30354 * x,
            0.3764 + 0.026914 * (x - wave)};
    }
    const double angle      = ((x + 1.00667) * (x - 0.238604)) / (0.507522 - x * 0.15677);
    const double modulation = 0.0625835 + 1.37932 * x + 1.19692 * std::cos(angle);
    return {
        0.862 - 0.143 * x * x,
        0.344213 + 0.379685 * std::cos(modulation),
        250.0,
        0.316072 + 0.0778917 * x + 0.146209 * std::cos(2.11193 + 3.38707 * x)};
}

/**
 * @brief Keep one HG term inline and share any nontrivial distribution across snapshots.
 * @param result Coefficients that own the resulting distribution.
 * @param list Flat spectral terms in graph order.
 */
void Seal(VolumeCoefficients& result, VolumeDistribution list) {
    if (list.lobes_.empty()) {
        return;
    }
    if (list.lobes_.size() == 1) {
        const auto phase   = list.lobes_.front().phase_;
        result.anisotropy_ = phase.y < 0.f ? 0.f : phase.x;
        if (phase.y == 0.f) {
            return;
        }
    } else {
        double moment = 0;
        double mass   = 0;
        for (const auto& lobe : list.lobes_) {
            const auto   rgb    = lobe.scattering_;
            const double weight = double(rgb.x) + rgb.y + rgb.z;
            mass += weight;
            if (lobe.phase_.y >= 0.f) {
                moment += lobe.phase_.x * weight;
            }
        }
        if (mass <= 0) {
            return;
        }
        result.anisotropy_ = float(moment / mass);
        /*
         * The free-flight estimator already carries the total RGB coefficient.
         * As in Cycles, use a single probability for all angular channels.
         */
        for (auto& lobe : list.lobes_) {
            const auto rgb    = lobe.scattering_;
            lobe.probability_ = float((double(rgb.x) + rgb.y + rgb.z) / mass);
        }
    }
    result.distribution_ = std::make_shared<const VolumeDistribution>(std::move(list));
}

/**
 * @brief Coalesce repeated phases, including shared subgraphs, in coefficient space.
 * @param list Destination in graph order.
 * @param source One compiled volume closure.
 * @param scale Weight of the incoming edge.
 */
void Append(VolumeDistribution& list, const VolumeCoefficients& source, float scale) {
    if (scale == 0.f || source.scattering_ == glm::vec3{}) {
        return;
    }
    /*
     * Each source is already unique. Search only the opposite input.
     * A long chain of Add Shader nodes can copy its prefix linearly
     * without comparing every earlier term against every other term.
     */
    const auto prefix = list.lobes_.size();
    const auto add    = [&](const VolumeLobe& term) {
        const auto weight = term.scattering_ * scale;
        if (weight == glm::vec3{}) {
            return;
        }
        const auto end = list.lobes_.begin() + prefix;
        const auto found =
            std::ranges::find(list.lobes_.begin(), end, term.phase_, &VolumeLobe::phase_);
        if (found == end) {
            list.lobes_.push_back({weight, term.phase_});
        } else {
            found->scattering_ += weight;
        }
    };
    if (source.distribution_) {
        for (const auto& term : source.distribution_->lobes_) {
            add(term);
        }
    } else {
        add({source.scattering_, Quadratic(source.anisotropy_)});
    }
}

}

/**
 * @brief Resolve a homogeneous Principled Volume on a mesh without voxel attributes.
 * @param inputs Authored color, extinction and thermal sockets.
 * @param forward Use real-time field defaults, thresholds and spectrum filtering.
 * @return Optical and source coefficients before weighting by a shader combiner.
 * @throws std::domain_error For unsupported sockets or nonfinite optical quantities.
 */
VolumeCoefficients VolumeCoefficients::Principled(const Inputs& inputs, bool forward) {
    inputs.Require(
        {"color",
         "density",
         "anisotropy",
         "absorptionColor",
         "emissionStrength",
         "emissionColor",
         "blackbodyIntensity",
         "blackbodyTint",
         "temperature"},
        {"colorAttribute", "densityAttribute", "temperatureAttribute"});

    /*
     * Missing color and density grids are multiplicative identities.
     * Absorption acts on the fraction left over after scattering. Apply
     * the square root to the tint before computing the remaining loss.
     */
    const float cutoff  = forward ? 1.e-5f : 0.f;
    const auto  density = inputs.Scalar("density", 1.f);
    const auto  color   = glm::max(inputs.Vector("color", glm::vec3{0.5f}), 0.f);
    const auto  tint    = glm::max(inputs.Vector("absorptionColor", glm::vec3{}), 0.f);
    const auto  scale   = density > cutoff ? density : 0.f;
    auto        result  = Scatter(inputs, color * scale);
    result.absorption_  = glm::max(1.f - color, 0.f) * glm::max(1.f - glm::sqrt(tint), 0.f) * scale;

    /*
     * The two emission mechanisms are independent of density. Keeping
     * them separate also preserves the signed path-traced thermal color.
     */
    const auto strength = inputs.Scalar("emissionStrength", 0.f);
    if (strength > cutoff) {
        const auto source = inputs.Vector("emissionColor", glm::vec3{1.f});
        result.emission_  = strength * (forward ? glm::max(source, 0.f) : source);
    }
    const auto heat = inputs.Scalar("blackbodyIntensity", 0.f);
    if (heat > (forward ? 1.e-3f : 0.f)) {
        /*
         * The forward sampler reads zero for an unbound temperature
         * grid. Clearing its name requests the constant multiplier one.
         * The path tracer uses the authored temperature in both cases.
         */
        const auto field = inputs.node_.properties_.find("temperatureAttribute");
        const bool named = field == inputs.node_.properties_.end() ||
                           !std::get<std::string>(field->second).empty();
        const float kelvin =
            forward && named ? 0.f : std::max(0.f, inputs.Scalar("temperature", 1000.f));
        const auto      square    = kelvin * kelvin;
        constexpr float kRadiance = 5.670373e-14f / std::numbers::pi_v<float>;
        const float     intensity = kRadiance * ((1.f - heat) + heat * (square * square));
        if (intensity > cutoff) {
            const auto dye = inputs.Vector("blackbodyTint", glm::vec3{1.f});
            const auto light =
                forward ? BlackbodyColor(kelvin, true) : VolumeBlackbodyColor(kelvin);
            result.emission_ += light * intensity * (forward ? glm::max(dye, 0.f) : dye);
        }
    }
    for (int channel = 0; channel < 3; ++channel) {
        if (!std::isfinite(result.absorption_[channel] + result.scattering_[channel]) ||
            !std::isfinite(result.emission_[channel])) {
            throw std::domain_error("Principled Volume coefficient overflow");
        }
    }
    return result;
}

/**
 * @brief Resolve direct transport coefficients independently of color and density.
 * @param inputs Uniform scalar and RGB expressions on a coefficient node.
 * @return Absorption, scattering, source radiance and the selected phase law.
 * @throws std::domain_error For negative absorption or scattering, nonfinite values
 * or spatially varying inputs.
 */
VolumeCoefficients VolumeCoefficients::FromInputs(const Inputs& inputs) {
    inputs.Require(
        {"absorption",
         "scatter",
         "emission",
         "anisotropy",
         "ior",
         "alpha",
         "backscatter",
         "diameter"},
        {"phase"});

    /*
     * Blender exposes three vector sockets. Treat a scalar producer as
     * an equal coefficient in all channels. Signed emission can cancel
     * across Add Shader branches, but negative extinction cannot be sampled.
     */
    const auto absorption = inputs.Vector("absorption", glm::vec3{1.f});
    const auto scatter    = inputs.Vector("scatter", glm::vec3{1.f});
    const auto emission   = inputs.Vector("emission", glm::vec3{});
    for (int i = 0; i < 3; ++i) {
        if (absorption[i] < 0.f || scatter[i] < 0.f || !std::isfinite(absorption[i] + scatter[i]) ||
            !std::isfinite(emission[i])) {
            throw std::domain_error("Invalid volume coefficients");
        }
    }
    auto result                   = Scatter(inputs, scatter);
    result.absorption_            = absorption;
    result.emission_              = emission;
    result.explicit_coefficients_ = true;
    result.has_scatter_           = false;
    return result;
}

/**
 * @brief Lower the active phase sockets of a uniform Volume Scatter node.
 * @param inputs Captured shader node and resolved operands.
 * @param scattering Linear RGB scattering coefficient.
 * @return Independent real-time and path-traced angular data.
 * @throws std::domain_error For an unknown phase or nonrepresentable coefficient.
 */
VolumeCoefficients VolumeCoefficients::Scatter(const Inputs& inputs, glm::vec3 scattering) {
    VolumeCoefficients result;
    result.scattering_      = scattering;
    result.has_scatter_     = true;
    const auto         name = inputs.Property<std::string>("phase", "HENYEY_GREENSTEIN");
    VolumeDistribution list;
    if (name == "HENYEY_GREENSTEIN" || name == "DRAINE") {
        const float g              = std::clamp(inputs.Scalar("anisotropy", 0.f), -0.999f, 0.999f);
        result.forward_anisotropy_ = g;
        const auto phase = Quadratic(g, name == "DRAINE" ? inputs.Scalar("alpha", 0.5f) : 0.f);
        if (phase.y == 0.f) {
            result.anisotropy_ = g;
            return result;
        }
        list.lobes_.push_back({scattering, phase});
    } else if (name == "RAYLEIGH") {
        list.lobes_.push_back({scattering, Quadratic(0.f, 1.f)});
    } else if (name == "FOURNIER_FORAND") {
        const auto phase =
            FournierForand(inputs.Scalar("ior", 1.33f), inputs.Scalar("backscatter", 0.1f));
        list.lobes_.push_back({scattering, phase});
    } else if (name == "MIE") {
        const auto fit = DropletFit(inputs.Scalar("diameter", 20.f));
        list.lobes_.reserve(2);
        list.lobes_.push_back({scattering * (1.f - fit.w), Quadratic(fit.x)});
        list.lobes_.push_back({scattering * fit.w, Quadratic(fit.y, fit.z)});
    } else {
        throw std::domain_error("Unknown Volume Scatter phase: " + name);
    }
    Seal(result, std::move(list));
    return result;
}

/**
 * @brief Combine homogeneous media without averaging the individual phase functions.
 * @param first Left closure.
 * @param second Right closure.
 * @param a Weight applied to the left closure.
 * @param b Weight applied to the right closure.
 * @return Closure with additive extinction and per-lobe scattering coefficients.
 * @throws std::domain_error For a nonfinite extinction coefficient.
 */
VolumeCoefficients VolumeCoefficients::Combine(
    const VolumeCoefficients& first,
    const VolumeCoefficients& second,
    float                     a,
    float                     b) {
    VolumeCoefficients result;
    result.absorption_            = a * first.absorption_ + b * second.absorption_;
    result.scattering_            = a * first.scattering_ + b * second.scattering_;
    result.emission_              = a * first.emission_ + b * second.emission_;
    result.explicit_coefficients_ = first.explicit_coefficients_ || second.explicit_coefficients_;
    const auto source             = result.emission_;
    if (!std::isfinite(source.x) || !std::isfinite(source.y) || !std::isfinite(source.z)) {
        throw std::domain_error("Volume emission overflow");
    }
    result.forward_anisotropy_ = a * first.forward_anisotropy_ + b * second.forward_anisotropy_;
    result.has_scatter_        = first.has_scatter_ || second.has_scatter_;
    const auto extinction      = result.absorption_ + result.scattering_;
    if (!std::isfinite(extinction.x) || !std::isfinite(extinction.y) ||
        !std::isfinite(extinction.z)) {
        throw std::domain_error("Volume extinction overflow");
    }
    /*
     * Retain the frozen list when mixing a graph with itself or adding
     * absorption alone. The real-time angular sum is accumulated separately.
     */
    const auto unchanged = [&](const VolumeCoefficients& source) {
        result.distribution_ = source.distribution_;
        result.anisotropy_   = source.anisotropy_;
        return result;
    };
    if (first.distribution_ && a == 1.f && (b == 0.f || second.scattering_ == glm::vec3{})) {
        return unchanged(first);
    }
    if (second.distribution_ && b == 1.f && (a == 0.f || first.scattering_ == glm::vec3{})) {
        return unchanged(second);
    }
    if (first.distribution_ && first.distribution_ == second.distribution_ && a + b == 1.f) {
        return unchanged(first);
    }
    if (!first.distribution_ && !second.distribution_) {
        if (a == 0.f || first.scattering_ == glm::vec3{} ||
            first.anisotropy_ == second.anisotropy_) {
            result.anisotropy_ = second.anisotropy_;
            return result;
        }
        if (b == 0.f || second.scattering_ == glm::vec3{}) {
            result.anisotropy_ = first.anisotropy_;
            return result;
        }
    }
    /*
     * The two unmerged list lengths give a tight upper bound on storage.
     */
    const auto count = [](const VolumeCoefficients& medium) {
        return medium.distribution_ ? medium.distribution_->lobes_.size() : std::size_t{1};
    };
    VolumeDistribution list;
    list.lobes_.reserve(count(first) + count(second));
    Append(list, first, a);
    Append(list, second, b);
    Seal(result, std::move(list));
    return result;
}

}
