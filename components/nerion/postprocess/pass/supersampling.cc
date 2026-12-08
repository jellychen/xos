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
    for (unsigned index = first; index < end; ++index) {
        // Positive camera offsets move the projected geometry left and up.
        const auto&     offset = kOffsets[pattern.samples_ - 2 + index];
        const glm::vec2 shift{-offset[0] / (8.0f * size.width_), offset[1] / (8.0f * size.height_)};
        auto            draw = pass;
        draw.target_         = source;
        draw.lighting_       = frame.lighting_.size();
        draw.clip_shift_     = shift;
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
        frame.passes_.emplace_back(
            CompositePass{source, output, pass.clip_, pass.clip_, 0, baseWeight + delta, true});
    }
}

}  // namespace XOS::Nerion::Detail
