/**
 * @file mask.cc
 * @brief Render depth-independent geometry coverage and preserve untouched stack pixels.
 */

#include "mask.h"
#include "mask-geometry.h"
#include "scratch.h"
#include "../../adapter/frame.h"
#include "../../scene/lod-history.h"
#include "../../scene/transforms.h"

#include <algorithm>
#include <array>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Keep rasterization, displacement and cutouts while dropping material shading.
 * @param draw Projected draw whose color attachments store mask coverage.
 */
void SetCoverageMaterial(Draw& draw) {
    const auto&                            material = draw.Material();
    const auto*                            surface  = material.Surface();
    MeshBasicMaterial                      coverage = material;
    std::optional<PrimitiveDraw::Settings> primitive;

    coverage.transparent_         = false;
    coverage.opacity_             = 1;
    coverage.unlit_.double_sided_ = material.DoubleSided();
    coverage.unlit_.light_map_.reset();
    coverage.unlit_.ao_map_.reset();
    // The stencil test only depends on fragments surviving alpha test. Blend opacity is irrelevant.
    if (surface) {
        coverage.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
        coverage.unlit_.alpha_cutoff_ = surface->alpha_test_;
    }
    if (!draw.geometry_->PointVertices().empty()) {
        auto points = draw.PointSettings();
        if (points.alpha_test_ > 0) {
            // The point shader applies its cutout to effective opacity. Preserve that comparison.
            points.alpha_test_ =
                material.Opacity() > 0 ? points.alpha_test_ / material.Opacity() : 2;
        } else {
            coverage.color_.a_ = 1;
            coverage.map_.reset();
            points.alpha_map_.reset();
            points.vertex_colors_ = false;
        }
        points.depth_write_ = true;
        primitive           = std::move(points);
    } else if (
        coverage.unlit_.alpha_mode_ != MeshBasicOptions::AlphaMode::MASK ||
        !(coverage.unlit_.alpha_cutoff_ > 0)) {
        coverage.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
        coverage.color_.a_          = 1;
        coverage.map_.reset();
    }
    if (!draw.geometry_->WideLineSegments().empty()) {
        // Retain wide-line dash and cap geometry, including the analytic edge discard.
        auto stroke      = draw.WideLineSettings();
        stroke.color_.a_ = 1;
        primitive        = std::move(stroke);
    }
    draw.line_depth_write_ = true;

    const auto replace = [&](MeshMaterial&& snapshot) {
        if (primitive) {
            // A mask changes only its own immutable primitive snapshot. Keep its clipped range.
            const auto visible = draw.VisibleInstanceRanges();
            draw.material_     = DrawMaterial{
                std::move(snapshot), std::move(*primitive), {visible.begin(), visible.end()}
            };
        } else {
            draw.material_ = std::move(snapshot);
        }
    };

    if (surface && surface->displacement_map_) {
        // The basic vertex path has no displacement sampler. Use an unlit environment with
        // only the vertex displacement and alpha-test inputs of the authored surface.
        MeshStandardMaterial displaced;
        static_cast<MeshBasicMaterial&>(displaced) = std::move(coverage);
        displaced.displacement_map_                = surface->displacement_map_;
        displaced.displacement_scale_              = surface->displacement_scale_;
        displaced.displacement_bias_               = surface->displacement_bias_;
        displaced.alpha_test_                      = surface->alpha_test_;
        displaced.double_sided_                    = surface->double_sided_;
        replace(std::move(displaced));
    } else {
        replace(std::move(coverage));
    }
}

}  // namespace

/**
 * @brief Rasterize a new mask into scratch and pin its coverage for following effects.
 * @param frame Submission recording scene passes and transient attachments.
 * @param source Previous stack stage, protected during allocation.
 * @param mask Camera, geometry and coverage sense for the new region.
 */
void PostMask::Set(Frame& frame, unsigned source, const MaskGeometry& mask) {
    if (mask.clear_) {
        Reset(frame);
    }
    const auto                  size   = frame.targets_[source].size_;
    auto                        target = AcquireScratch(frame, size, false, std::array{source});
    const auto                  first  = frame.draws_.size();
    const auto                  lightingIndex = frame.lighting_.size();
    auto&                       lighting      = frame.lighting_.emplace_back();
    std::unique_ptr<ShadowPlan> unusedShadows;
    LodHistory                  lods;
    // A subtractive update of an initially empty stencil cannot add any coverage.
    if (mask.clear_ || coverage_ || !mask.inverse_) {
        lods.Begin(mask.scene_, mask.camera_);
        static_cast<void>(AppendSceneDraws(
            mask.scene_,
            mask.camera_,
            float(size.width_) / size.height_,
            {1, 1, 0, 0},
            size,
            size,
            false,
            pixel_ratio_,
            size.height_ / pixel_ratio_,
            frame.draws_,
            frame.raster_materials_,
            lighting,
            unusedShadows,
            LodHistory{},
            lods,
            true));
    }
    const auto count = frame.draws_.size() - first;
    if (count > 0) {
        std::size_t  previousGroup = 0;
        DrawMaterial authored;
        DrawMaterial coverage;
        for (auto& draw : std::span{frame.draws_}.subspan(first)) {
            draw.rigid_instance_run_ = 0;
            if (previousGroup && draw.instance_group_ == previousGroup &&
                draw.material_.Shares(authored)) {
                // Triangle placements share cutout and displacement. The RGB tint stays local.
                draw.material_         = coverage;
                draw.line_depth_write_ = true;
            } else {
                previousGroup = draw.instance_group_;
                authored      = draw.material_;
                SetCoverageMaterial(draw);
                coverage = draw.material_;
            }
        }
        frame.passes_.emplace_back(DrawPass{
            .target_         = target,
            .clip_           = {0, 0, size.width_, size.height_},
            .first_          = first,
            .count_          = count,
            .lighting_       = lightingIndex,
            .pixel_ratio_    = pixel_ratio_,
            .logical_height_ = size.height_ / pixel_ratio_,
            .clear_color_    = {0, 0,           0,            0}
        });
    } else {
        frame.lighting_.pop_back();
        frame.passes_.emplace_back(ClearPass{
            target, {0, 0, 0, 0}
        });
    }
    if (coverage_) {
        // A partial write preserves the old coverage outside the newly rasterized geometry.
        // Convert inverted prior coverage into explicit bits when updating it.
        const auto merged = AcquireScratch(frame, size, false, std::array{source, target});
        frame.passes_.emplace_back(TransitionPass{
            .source_   = *coverage_,
            .to_       = target,
            .target_   = merged,
            .controls_ = {inverse_ ? 1.0f : 0.0f, 0, 0, mask.inverse_ ? 3.0f : 2.0f},
            .coverage_ = target
        });
        Reset(frame);
        target = merged;
    }
    // Full-resolution filters may acquire scratch of the same format while the mask is live.
    frame.occupied_scratch_.push_back(target);
    coverage_ = target;
    inverse_  = mask.clear_ && mask.inverse_;
    active_   = true;
}

/**
 * @brief Write either the effect result or the original pixel with no blend or resampling.
 * @param frame Current submission and attachment pool.
 * @param source Current image read by the effect.
 * @param filtered Image produced by the effect.
 * @param finalTarget Optional host target available as a write destination only.
 * @return The resulting color attachment.
 */
unsigned PostMask::Apply(
    Frame&                  frame,
    unsigned                source,
    unsigned                filtered,
    std::optional<unsigned> finalTarget) const {
    if (!Active() || source == filtered) {
        return filtered;
    }
    const auto& image = frame.targets_[filtered];
    const auto  target =
        finalTarget ? *finalTarget
                     : AcquireScratch(frame, image.size_, image.hdr_, std::array{source, filtered});
    frame.passes_.emplace_back(TransitionPass{
        .source_   = source,
        .to_       = filtered,
        .target_   = target,
        .controls_ = {0, 0, 0, inverse_ ? -1.0f : 1.0f},
        .coverage_ = coverage_
    });
    return target;
}

/**
 * @brief Return the mask image to scratch once all queued consumers precede future writes.
 * @param frame Submission holding the reserved scratch indices.
 */
void PostMask::Reset(Frame& frame) noexcept {
    if (coverage_) {
        std::erase(frame.occupied_scratch_, *coverage_);
        coverage_.reset();
    }
    active_ = false;
}

}  // namespace XOS::Nerion::Detail
