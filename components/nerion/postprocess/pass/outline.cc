/**
 * @file outline.cc
 * @brief Builds selection masks and reuses scratch targets across OutlinePass stages.
 */

#include "outline.h"
#include "scratch.h"
#include "../../adapter/frame.h"
#include "../../scene/object-3d.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <unordered_set>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Collect each selected scene subtree once, even if a parent and child were both selected.
 * @param node Root whose descendants also receive the outline.
 * @param objects Set of selected node identities used to partition the scene draws.
 */
void AddSelection(const Object3D& node, std::unordered_set<const Object3D*>& objects) {
    if (objects.insert(&node).second) {
        for (const auto& child : node.Children()) {
            AddSelection(*child, objects);
        }
    }
}

/**
 * @brief Report whether a prepared packet contributes a triangle surface to the mask.
 * @param item Scene packet with transform and animation already evaluated.
 * @return True for visible mesh geometry in the camera's selected scene layers.
 */
bool HasSilhouette(const Draw& item) noexcept {
    return item.object_ && !item.geometry_->IsLine() &&
           item.geometry_->WideLineSegments().empty() && item.geometry_->PointVertices().empty();
}

/**
 * @brief Capture either side of the selection with a double-sided opaque silhouette material.
 * @param frame Submission holding source draw packets and intermediate attachments.
 * @param scene Centered scene projection and draw range.
 * @param objects Mesh or group identities included by the selection.
 * @param selected True to record selected surfaces, false to record occluders.
 * @param target Attachment with sampleable native depth.
 */
void AppendSilhouettes(
    Frame&                                     frame,
    const DrawPass&                            scene,
    const std::unordered_set<const Object3D*>& objects,
    bool                                       selected,
    unsigned                                   target) {
    auto pass    = scene;
    pass.target_ = target;
    pass.first_  = frame.draws_.size();
    pass.environment_.reset();
    pass.transmission_start_.reset();
    pass.screen_lighting_.reset();
    pass.shadows_     = nullptr;
    pass.clear_color_ = {1, 1, 1, 1};

    // A single material override reproduces Three.js depth/mask draws regardless of beauty
    // opacity, texture cutouts or face policy. Share the geometry and copy only active deformation.
    MeshBasicMaterial silhouette{
        {0, 0, 0, 1}
    };
    silhouette.unlit_.double_sided_ = true;
    for (std::size_t index = scene.first_; index < scene.first_ + scene.count_; ++index) {
        const auto& item = frame.draws_[index];
        if (HasSilhouette(item) && objects.contains(item.object_) == selected) {
            frame.draws_.push_back(
                {.geometry_  = item.geometry_,
                 .material_  = silhouette,
                 .transform_ = item.transform_,
                 .model_     = item.model_,
                 .palette_   = item.palette_,
                 .morph_     = item.morph_});
        }
    }
    pass.count_ = frame.draws_.size() - pass.first_;
    frame.passes_.emplace_back(pass);
}

/**
 * @brief Add a color-only operation with valid fallback bindings for unused inputs.
 * @param frame Submission that owns the sampled and destination images.
 * @param stage Operation run on the GPU.
 * @param source Primary image, reused for bindings the shader stage does not access.
 * @param target Destination image.
 * @return Recorded pass for any additional controls or inputs.
 */
OutlinePass& AppendStage(Frame& frame, OutlinePass::Stage stage, unsigned source, unsigned target) {
    return std::get<OutlinePass>(frame.passes_.emplace_back(OutlinePass{
        stage, {source, source, source, source, source},
         target, {static_cast<float>(stage)}
    }));
}

/**
 * @brief Schedule one separable Gaussian direction using the destination pixel size.
 * @param frame Submission receiving the blur draw.
 * @param source Edge or prior blur image.
 * @param target Destination attachment.
 * @param thickness Distance to the last tap in reduced texels.
 * @param horizontal True to filter along X, false for Y.
 */
void AppendBlur(Frame& frame, unsigned source, unsigned target, float thickness, bool horizontal) {
    auto&      pass   = AppendStage(frame, OutlinePass::Stage::BLUR, source, target);
    const auto extent = frame.targets_[target].size_;
    pass.controls_[1] = horizontal ? thickness / (4 * extent.width_) : 0.0f;
    pass.controls_[2] = horizontal ? 0.0f : thickness / (4 * extent.height_);
}

/**
 * @brief Round a reduced dimension to the nearest texel, keeping small Views nonempty.
 * @param extent Original extent.
 * @param divisor Integer resolution ratio.
 * @return Reduced physical extent.
 */
PixelSize Reduce(PixelSize extent, int divisor) noexcept {
    return {
        std::max(1, (extent.width_ + divisor / 2) / divisor),
        std::max(1, (extent.height_ + divisor / 2) / divisor)};
}

}  // namespace

/**
 * @brief Compare owner identities so a style-only change can reuse its geometry mask.
 * @param options Current stack options for the selected nodes.
 * @return True if both masks describe the same selection in the same order.
 */
bool OutlineMask::Matches(const OutlineOptions& options) const noexcept {
    return options_.get() == &options ||
           std::ranges::equal(
               options_->selected_, options.selected_, [](const auto& a, const auto& b) {
                   return !a.owner_before(b) && !b.owner_before(a);
               });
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
 * @brief Publish native depth comparisons as a retained, backend-independent outline mask.
 * @param frame Current submission.
 * @param draw Original draw range with the centered camera projection.
 * @param options Selection whose silhouettes are requested.
 * @param previous Last retained mask for this selection, if any.
 * @return Retained target or an empty target when the selection is outside the visible scene.
 */
OutlineMask AppendOutlineMask(
    Frame&                                       frame,
    const DrawPass&                              draw,
    const std::shared_ptr<const OutlineOptions>& options,
    const OutlineMask*                           previous) {
    std::unordered_set<const Object3D*> objects;
    for (const auto& weak : options->selected_) {
        if (const auto node = weak.lock()) {
            AddSelection(*node, objects);
        }
    }
    // Skip both depth draws when none of the selected triangles are visible to this camera.
    const auto draws = std::span{frame.draws_}.subspan(draw.first_, draw.count_);
    if (objects.empty() || std::ranges::none_of(draws, [&](const Draw& item) {
            return HasSilhouette(item) && objects.contains(item.object_);
        })) {
        return {options, {}};
    }
    const auto extent    = draw.clip_.Size();
    const auto selected  = AcquireScratch(frame, extent, false, std::array{draw.target_});
    const auto occluders = AcquireScratch(frame, extent, false, std::array{draw.target_, selected});
    frame.targets_[selected].sample_depth_  = true;
    frame.targets_[occluders].sample_depth_ = true;

    // Both consumers reference the same prepared transform and skin/morph inputs as the beauty.
    frame.draws_.reserve(frame.draws_.size() + draw.count_);
    AppendSilhouettes(frame, draw, objects, true, selected);
    AppendSilhouettes(frame, draw, objects, false, occluders);

    const bool  reuse = previous && previous->target_.image_ && previous->target_.size_ == extent;
    FrameTarget attachment{
        .size_        = extent,
        .image_       = reuse ? previous->target_.image_ : std::make_shared<const std::byte>(),
        .initialized_ = reuse};
    const auto target = static_cast<unsigned>(frame.targets_.size());
    frame.targets_.push_back(attachment);
    auto& mask              = AppendStage(frame, OutlinePass::Stage::MASK, selected, target);
    mask.inputs_[1]         = occluders;
    mask.inputs_[2]         = selected;
    attachment.initialized_ = true;
    return {options, std::move(attachment)};
}

/**
 * @brief Detect, soften and blend the outline at this position in the image stack.
 * @param frame Frame holding the beauty and full-resolution mask.
 * @param source Beauty image produced by the preceding stack stage.
 * @param target Replacement image receiving the combined result.
 * @param mask Index of the retained full-resolution selection mask.
 * @param options Appearance controls evaluated for this composition.
 */
void AppendOutline(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    unsigned              mask,
    const OutlineOptions& options) {
    using Stage        = OutlinePass::Stage;
    const auto full    = frame.targets_[source].size_;
    const auto reduced = Reduce(full, static_cast<int>(options.downsample_ratio_));
    auto       edge    = mask;
    auto       glow    = mask;
    if (options.edge_strength_ > 0) {
        auto smallMask = mask;
        if (reduced != full) {
            smallMask = AcquireScratch(frame, reduced, true, std::array{source, target, mask});
            AppendStage(frame, Stage::REDUCE, mask, smallMask);
        }
        edge = AcquireScratch(frame, reduced, true, std::array{source, target, mask, smallMask});
        auto&      detect  = AppendStage(frame, Stage::EDGE, smallMask, edge);
        const auto visible = options.visible_edge_color_;
        const auto hidden  = options.hidden_edge_color_;
        float      pulse   = 1;
        if (options.pulse_period_ > 0) {
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            pulse          = static_cast<float>(
                0.625 + 0.375 * std::cos(
                                    std::chrono::duration<double>(now).count() * 10.0 /
                                    options.pulse_period_));
        }
        detect.controls_ = {
            static_cast<float>(Stage::EDGE),
            1.0f / reduced.width_,
            1.0f / reduced.height_,
            0,
            visible.r_ * pulse,
            visible.g_ * pulse,
            visible.b_ * pulse,
            0,
            hidden.r_ * pulse,
            hidden.g_ * pulse,
            hidden.b_ * pulse,
            0};
        if (options.edge_thickness_ > 0) {
            // Detection has consumed the reduced mask, so it can hold the horizontal blur.
            const auto blur =
                AcquireScratch(frame, reduced, true, std::array{source, target, mask, edge});
            AppendBlur(frame, edge, blur, options.edge_thickness_, true);
            AppendBlur(frame, blur, edge, options.edge_thickness_, false);
        }
        if (options.edge_glow_ > 0) {
            const auto wide = Reduce(reduced, 2);
            const auto blur =
                AcquireScratch(frame, wide, true, std::array{source, target, mask, edge});
            glow = AcquireScratch(frame, wide, true, std::array{source, target, mask, edge, blur});
            AppendBlur(frame, edge, blur, 4, true);
            AppendBlur(frame, blur, glow, 4, false);
        }
    }
    auto& overlay        = AppendStage(frame, Stage::OVERLAY, source, target);
    overlay.inputs_      = {source, mask, edge, glow, mask};
    overlay.controls_[1] = options.edge_strength_;
    overlay.controls_[2] = options.edge_glow_;
    overlay.controls_[3] = options.pattern_ ? 1.0f : 0.0f;
    overlay.pattern_     = options.pattern_;
}

}  // namespace XOS::Nerion::Detail
