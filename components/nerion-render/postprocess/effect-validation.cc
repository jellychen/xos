/**
 * @file effect-validation.cc
 * @brief Validate postprocess settings when users edit scenes, views and effects.
 */

#include "effect-validation.h"
#include "gtao-options.h"
#include "outline-options.h"
#include "sao-options.h"
#include "ssao-options.h"
#include "ssr-options.h"
#include "../core/pixel-size.h"
#include "../scene/texture.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate the sampling controls before they become GPU loop bounds and divisors.
 * @param options User-supplied range, sensitivity and sample counts.
 * @throws std::invalid_argument If a parameter is outside its supported range.
 */
void ValidateGtao(const GtaoOptions& options) {
    /*
     * Denominators and exponents must stay finite. Only the optional filter accepts a zero radius.
     */
    const auto nonnegative = [](float value) { return value >= 0 && std::isfinite(value); };
    const auto positive    = [&](float value) { return value > 0 && nonnegative(value); };
    if (!positive(options.radius_) || !positive(options.distance_exponent_) ||
        !positive(options.thickness_) || !positive(options.scale_) ||
        !(options.distance_falloff_ >= 0 && options.distance_falloff_ <= 1) ||
        !(options.blend_intensity_ >= 0 && options.blend_intensity_ <= 1) ||
        !positive(options.denoise_luma_phi_) || !positive(options.denoise_depth_phi_) ||
        !nonnegative(options.denoise_normal_phi_) || !nonnegative(options.denoise_radius_) ||
        !nonnegative(options.denoise_rings_) || !positive(options.denoise_radius_exponent_) ||
        options.samples_ == 0 || options.samples_ > 64 || options.denoise_samples_ == 0 ||
        options.denoise_samples_ > 64 || options.output_ > GtaoOptions::Output::OFF) {
        throw std::invalid_argument("Invalid GTAO horizon, Poisson filter or output controls");
    }
    const auto& depth  = options.depth_texture_;
    const auto& normal = options.normal_texture_;
    /*
     * Mixing projected surfaces or applying a transfer curve corrupts reconstructed positions.
     */
    if (bool(depth) != bool(normal) ||
        (depth && (depth->GetImage().size_ != normal->GetImage().size_ ||
                   depth->ColorSpace() != TextureColorSpace::LINEAR ||
                   normal->ColorSpace() != TextureColorSpace::LINEAR))) {
        throw std::invalid_argument("GTAO requires matching linear depth and normal textures");
    }
    if (options.clip_box_) {
        const auto&      lo = options.clip_box_->minimum_;
        const auto&      hi = options.clip_box_->maximum_;
        const std::array bounds{lo.x_, lo.y_, lo.z_, hi.x_, hi.y_, hi.z_};
        if (lo.x_ > hi.x_ || lo.y_ > hi.y_ || lo.z_ > hi.z_ ||
            !std::ranges::all_of(bounds, [](float value) { return std::isfinite(value); })) {
            throw std::invalid_argument("GTAO clip box needs finite ordered world-space bounds");
        }
    }
}

/**
 * @brief Validate domains used by the normalized distance, Gaussian and shader loop.
 * @param options Requested spiral and filter controls.
 * @throws std::invalid_argument If a control is out of range.
 */
void ValidateSao(const SaoOptions& options) {
    const auto nonnegative = [](float value) { return value >= 0 && std::isfinite(value); };
    if (!nonnegative(options.bias_) || !nonnegative(options.intensity_) ||
        !(options.scale_ > 0 && std::isfinite(options.scale_)) ||
        !nonnegative(options.kernel_radius_) || !nonnegative(options.min_resolution_) ||
        options.blur_radius_ > 64 || !nonnegative(options.blur_depth_cutoff_) ||
        !(options.blur_standard_deviation_ > 0 &&
          std::isfinite(options.blur_standard_deviation_)) ||
        options.output_ > SaoOptions::Output::NORMAL) {
        throw std::invalid_argument("Invalid SAO spiral, blur or output controls");
    }
}

/**
 * @brief Check controls that are used by both the CPU planner and the GPU kernel.
 * @param options User-supplied SSAO controls.
 * @throws std::invalid_argument If a control is out of range.
 */
void ValidateSsao(const SsaoOptions& options) {
    if (!(options.kernel_radius_ >= 0) || !std::isfinite(options.kernel_radius_) ||
        !(options.min_distance_ >= 0 && options.max_distance_ >= options.min_distance_) ||
        !std::isfinite(options.max_distance_) || options.kernel_size_ == 0 ||
        options.kernel_size_ > 64 || options.output_ > SsaoOptions::Output::NORMAL) {
        throw std::invalid_argument("Invalid SSAO kernel, depth range or output");
    }
}

/**
 * @brief Validate the finite reflection parameters before the trace uses them.
 * @param options Opacity, raster scale, ray distances and output mode.
 * @throws std::invalid_argument For negative distances or controls outside their domains.
 */
void ValidateSsr(const SsrOptions& options) {
    if (!(options.opacity_ >= 0 && options.opacity_ <= 1) ||
        !(options.max_distance_ > 0 && std::isfinite(options.max_distance_)) ||
        !(options.thickness_ >= 0 && std::isfinite(options.thickness_)) ||
        !(options.resolution_scale_ > 0 && options.resolution_scale_ <= 1) ||
        options.output_ > SsrOptions::Output::BEAUTY) {
        throw std::invalid_argument("Invalid SSR opacity, ray distances, scale or output");
    }
}

/**
 * @brief Reject invalid edge color, blur extent and animation values.
 * @param options User-supplied outline controls.
 * @throws std::invalid_argument When a control cannot be represented by the native pass.
 */
void ValidateOutline(const OutlineOptions& options) {
    const auto valid = [](float value) { return std::isfinite(value) && value >= 0; };
    const auto color = [&](const Color& value) {
        return valid(value.r_) && valid(value.g_) && valid(value.b_);
    };
    if (!color(options.visible_edge_color_) || !color(options.hidden_edge_color_) ||
        !valid(options.edge_strength_) || !valid(options.edge_thickness_) ||
        !valid(options.edge_glow_) || !valid(options.pulse_period_) ||
        options.downsample_ratio_ == 0 ||
        options.downsample_ratio_ > unsigned(maxFramebufferExtent)) {
        throw std::invalid_argument("Invalid Outline color, gain, radius, pulse or pixel divisor");
    }
}

/**
 * @brief Check the requested number of samples before storing scene settings.
 * @param samples Requested samples per render.
 * @throws std::invalid_argument When no jitter pattern exists for the count.
 */
void ValidateSceneSamples(unsigned samples) {
    if (!std::has_single_bit(samples) || samples > 32) {
        throw std::invalid_argument("Scene AA samples must be 1, 2, 4, 8, 16 or 32");
    }
}

/**
 * @brief Validate a finite outline multiplier and a usable physical-pixel divisor.
 * @param options Optional configuration inherited from a scene or set on a View.
 * @throws std::invalid_argument When a supplied setting is outside the supported range.
 */
void ValidateRenderPixelated(const std::optional<RenderPixelatedOptions>& options) {
    if (options &&
        (options->pixel_size_ == 0 || options->pixel_size_ > unsigned(maxFramebufferExtent) ||
         !(options->normal_edge_strength_ >= 0) || !std::isfinite(options->normal_edge_strength_) ||
         !(options->depth_edge_strength_ >= 0 && options->depth_edge_strength_ <= 1))) {
        throw std::invalid_argument("Invalid RenderPixelated pixel size or outline strength");
    }
}

}  // namespace XOS::Nerion::Detail
