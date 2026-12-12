/**
 * @file supersampling.cc
 * @brief Reuse one geometry range and scratch image across the r187 SSAA sample pattern.
 */

#include "supersampling.h"
#include "scratch.h"
#include "../../adapter/clip-shift.h"
#include "../../adapter/frame.h"
#include "../../adapter/scene-raster.h"

#include <array>
#include <bit>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Ordered offsets in sixteenths of a physical pixel from Three.js r187 SSAARenderPass.
 * @see three-license.txt
 */
constexpr std::array<std::array<int, 2>, 62> kOffsets{
    {{4, 4},   {-4, -4}, {-2, -6}, {6, -2},  {-6, 2},  {2, 6},   {1, -3},  {-1, 3},  {5, 1},
     {-3, -5}, {-5, 5},  {-7, -1}, {3, 7},   {7, -7},  {1, 1},   {-1, -3}, {-3, 2},  {4, -1},
     {-5, -2}, {2, 5},   {5, 3},   {3, -5},  {-2, 6},  {0, -7},  {-4, -6}, {-6, 4},  {-8, 0},
     {7, -4},  {6, 7},   {-7, -8}, {-4, -7}, {-7, -5}, {-3, -5}, {-5, -4}, {-1, -4}, {-2, -2},
     {-6, -1}, {-4, 0},  {-7, 1},  {-1, 2},  {-6, 3},  {-3, 3},  {-7, 6},  {-3, 6},  {-5, 7},
     {-1, 7},  {5, -7},  {1, -6},  {6, -5},  {4, -4},  {2, -3},  {7, -2},  {1, -1},  {4, -1},
     {2, 1},   {6, 2},   {0, 4},   {4, 4},   {2, 5},   {7, 5},   {5, 6},   {3, 7}}
};

/**
 * @brief Generate one dimension of the Halton sequence used by Eevee's film sampler.
 * @param index One-based sample number.
 * @param base Two for horizontal position and three for vertical position.
 * @param rotation Fraction of a pixel added before wrapping.
 * @return Signed offset in pixel units.
 * @see Blender v4.3.2 eevee_sampling.cc, Sampling::step.
 */
[[nodiscard]] constexpr float FilmOffset(unsigned index, unsigned base, double rotation) noexcept {
    double place = 1.0 / base;
    /*
     * Reverse the digits in the selected prime base. Use double precision
     * so that the first vertical position wraps at exactly one.
     */
    while (index) {
        rotation += (index % base) * place;
        index /= base;
        place /= base;
    }
    return float(rotation - (rotation >= 1.0 ? 1.5 : 0.5));
}

/**
 * @brief Reuse the same deterministic pixel sequence on all four devices.
 */
constexpr auto kFilmOffsets = [] {
    std::array<std::array<float, 2>, 32> offsets{};
    /*
     * A prefix remains valid for partial progressive frames and shorter SSAA runs.
     */
    for (unsigned i = 0; i < offsets.size(); ++i) {
        offsets[i] = {FilmOffset(i + 1, 2, 0.5), FilmOffset(i + 1, 3, 2.0 / 3.0)};
    }
    return offsets;
}();

}  // namespace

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
 * @brief Record one clear, N jittered scene draws and N weighted additive blends.
 * @param frame Current native submission.
 * @param pass Scene draw recorded once at its centered projection.
 * @param options Validated controls for two or more samples.
 * @param retainDepth Whether an unjittered depth attachment must survive the blend.
 */
void AppendSupersampling(
    Frame&             frame,
    const DrawPass&    pass,
    const SsaaOptions& options,
    bool               retainDepth) {
    const auto output                    = pass.target_;
    frame.targets_[output].sample_depth_ = retainDepth;
    if (retainDepth) {
        // Bokeh uses one centered depth image. The color from this draw is cleared below.
        frame.passes_.emplace_back(pass);
    }
    frame.passes_.emplace_back(ClearPass{
        output, {0, 0, 0, 0}
    });
    AppendJitteredSamples(frame, pass, output, options, 0, options.samples_);
}

/**
 * @brief Render one interval of sample offsets through the shared View-sized scratch attachment.
 * @param frame Current submission with the original scene data.
 * @param pass Draw as recorded at the centered camera position.
 * @param output Linear color attachment receiving additive contributions.
 * @param pattern Total number of offsets and weighting convention.
 * @param first First sample to record.
 * @param end First sample outside the interval.
 */
void AppendJitteredSamples(
    Frame&             frame,
    const DrawPass&    pass,
    unsigned           output,
    const SsaaOptions& pattern,
    unsigned           first,
    unsigned           end) {
    const auto size   = pass.clip_.Size();
    const auto source = AcquireScratch(frame, size, true, std::array{output, pass.target_});
    // Each sample needs readable depth only while running its own screen-space lighting.
    frame.targets_[source].sample_depth_ |= pass.screen_lighting_.has_value();
    const float baseWeight = 1.0f / pattern.samples_;
    const auto  lighting   = frame.lighting_[pass.lighting_];
    const bool film = lighting.diffuse_gradient_[0].w > 0;
    /*
     * Preserve the r187 pattern in normal mode. A positive sample offset
     * moves the projected geometry left and up in the scratch raster.
     */
    for (unsigned index = first; index < end; ++index) {
        const auto& box = kOffsets[pattern.samples_ - 2 + index];
        const auto offset = film ? kFilmOffsets[index] :
            std::array{box[0] / 16.0f, box[1] / 16.0f};
        const glm::vec2 shift{-2 * offset[0] / size.width_, 2 * offset[1] / size.height_};
        auto            draw = pass;
        draw.target_         = source;
        draw.lighting_       = frame.lighting_.size();
        draw.clip_shift_     = shift;
        /*
         * Decorrelate the reflection lobe as well as the camera footprint.
         * The same atlas is consumed before the following sample overwrites it.
         */
        if (draw.screen_lighting_ && draw.screen_lighting_->reflection_history_) {
            draw.screen_lighting_->reflection_history_->sample_phase_ = index + 1;
        }
        // Sample offsets are separate from the immutable draw transforms and placement data.
        draw.reuse_sample_instances_ = end - first > 1;
        auto& projected              = frame.lighting_.emplace_back(lighting);
        projected.world_to_clip_     = ShiftClip(lighting.world_to_clip_, shift);
        projected.raster_.clipping_.SetRaster(frame.targets_[source].size_, shift);
        // Wide lines undo these two perspective offsets when recovering eye-space positions.
        if (projected.eye_direction_.w == 0) {
            projected.line_projection_.z += shift.x;
            projected.line_projection_.w += shift.y;
        }
        const float delta = pattern.unbiased_ ? ((index + 0.5f) * baseWeight - 0.5f) / 32.0f : 0.0f;
        AppendSceneRaster(frame, draw);
        CompositePass resolve{source, output, pass.clip_, pass.clip_, 0, baseWeight + delta, true};
        /*
         * Reuse the existing additive draw and its sampled color, with no extra
         * framebuffer or CPU readback for spatial reconstruction.
         */
        if (film) {
            resolve.film_offset_ = offset;
        }
        frame.passes_.emplace_back(resolve);
    }
}

}  // namespace XOS::Nerion::Detail
