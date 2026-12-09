/**
 * @file object-outlines.cc
 * @brief Record solid silhouette draws and a premultiplied Sobel contour for each style.
 */

#include "object-outlines.h"
#include "outline.h"
#include "scratch.h"

#include "../../adapter/frame.h"
#include "../../scene/object-3d.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Read the active style of a drawable with a solid silhouette.
 * @param draw Visible source packet from the camera draw range.
 * @return Borrowed settings or null when the packet contributes no contour.
 */
[[nodiscard]] const ObjectOutline* ActiveOutline(const Draw& draw) noexcept {
    if (!draw.object_ || !draw.object_->outline_ || !draw.geometry_->GaussianInstances().empty()) {
        return nullptr;
    }
    const auto& style = *draw.object_->outline_;
    const auto& color = style.color_;
    // Invalid or transparent styles never allocate a mask or reach the shader.
    return style.width_ > 0 && std::isfinite(style.width_) && color.a_ > 0 &&
                   std::isfinite(color.a_) && std::isfinite(color.r_) && std::isfinite(color.g_) &&
                   std::isfinite(color.b_)
               ? &style
               : nullptr;
}

/**
 * @brief Replace surface shading with white coverage while preserving primitive dimensions.
 * @param draw Visible packet providing line, point or mesh placement and deformation.
 * @param solid Shared white material for ordinary solid geometry.
 * @return Immutable coverage material, including authored line or point dimensions if used.
 */
[[nodiscard]] DrawMaterial MaskMaterial(const Draw& draw, const DrawMaterial& solid) {
    const auto* primitive = draw.material_.Primitive();
    if (!primitive) {
        return solid;
    }

    // Points and wide strokes own size, dash and clipped-instance ranges outside MeshMaterial.
    auto settings = primitive->settings_;
    if (auto* line = std::get_if<LineMaterial>(&settings)) {
        line->color_             = {1, 1, 1, 1};
        line->opacity_           = 1;
        line->vertex_colors_     = false;
        line->alpha_to_coverage_ = false;
    } else if (auto* points = std::get_if<PointDraw>(&settings)) {
        points->vertex_colors_ = false;
        points->alpha_map_.reset();
        points->alpha_test_ = 0;
    }
    return {
        MeshMaterial{solid.Get()},
        std::move(settings),
        {primitive->visible_.begin(), primitive->visible_.end()}
    };
}

}  // namespace

/**
 * @brief Group equal styles and reserve one reusable coverage target only when needed.
 * @param frame Current frame receiving solid-color draw packets.
 * @param scene Centered beauty projection and draw range.
 */
ObjectOutlines::ObjectOutlines(Frame& frame, const DrawPass& scene) {
    using StyleKey  = std::array<float, 5>;
    const auto hash = [](const StyleKey& values) {
        std::size_t key = 0;
        for (float value : values) {
            key ^= std::hash<float>{}(value) + 0x9e3779b9u + (key << 6u) + (key >> 2u);
        }
        return key;
    };
    std::unordered_map<StyleKey, std::size_t, decltype(hash)> byStyle;
    std::vector<std::vector<std::size_t>>                     selected;
    std::size_t                                               total = 0;

    // The beauty list already resolved visibility, layers, LOD, clipping and deformation.
    // Walk only that range and allocate selection storage upon its first enabled packet.
    for (std::size_t index = scene.first_; index < scene.first_ + scene.count_; ++index) {
        if (const auto* style = ActiveOutline(frame.draws_[index])) {
            const auto&    color = style->color_;
            const StyleKey key{style->width_, color.r_, color.g_, color.b_, color.a_};
            const auto [entry, inserted] = byStyle.try_emplace(key, groups_.size());
            if (inserted) {
                groups_.push_back({*style});
                selected.emplace_back();
            }
            selected[entry->second].push_back(index);
            ++total;
        }
    }
    if (total == 0) {
        return;
    }

    scene_ = scene;
    mask_  = AcquireScratch(frame, scene.clip_.Size(), false, std::array{scene.target_});
    frame.occupied_scratch_.push_back(*mask_);
    frame.draws_.reserve(frame.draws_.size() + total);
    MeshBasicMaterial white;
    white.fog_                 = false;
    white.unlit_.double_sided_ = true;
    white.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
    const DrawMaterial solid{std::move(white)};

    // One immutable material is shared by all solid meshes. Repeat only selected geometry;
    // retain skinning, morphs, authored ranges and the original projected placement.
    for (std::size_t group = 0; group < groups_.size(); ++group) {
        groups_[group].first_ = frame.draws_.size();
        groups_[group].count_ = selected[group].size();
        for (const auto index : selected[group]) {
            const auto& source = frame.draws_[index];
            frame.draws_.push_back(
                {.geometry_        = source.geometry_,
                 .material_        = MaskMaterial(source, solid),
                 .transform_       = source.transform_,
                 .model_           = source.model_,
                 .pose_            = source.pose_,
                 .instance_group_  = source.instance_group_,
                 .raster_material_ = source.raster_material_,
                 .range_           = source.range_});
        }
    }
    AppendMask(frame, scene, groups_.front());
}

/**
 * @brief Fill transparent black with the selected group's white silhouette.
 * @param frame Frame containing the immutable mask packets.
 * @param scene Centered projection of the beauty pass.
 * @param group Style group whose geometry is written.
 */
void ObjectOutlines::AppendMask(Frame& frame, const DrawPass& scene, const Group& group) const {
    frame.passes_.emplace_back(
        DrawPass{
            .target_         = *mask_,
            .clip_           = scene.clip_,
            .first_          = group.first_,
            .count_          = group.count_,
            .lighting_       = scene.lighting_,
            .pixel_ratio_    = scene.pixel_ratio_,
            .logical_height_ = scene.logical_height_,
            .clear_color_    = {0, 0, 0, 0}
    });
}

/**
 * @brief Generate a reusable contour image without modifying the View's beauty or depth.
 * @param frame Current submission containing the retained scene color and mask.
 * @param previous Last successfully painted contour layer, if available.
 * @return Recorded layer index, empty when the scene contributes no outlines.
 */
std::optional<unsigned> ObjectOutlines::Render(Frame& frame, const FrameTarget* previous) const {
    if (!mask_) {
        return std::nullopt;
    }
    const auto& scene = *scene_;
    const auto  size  = scene.clip_.Size();
    const bool  hdr   = frame.targets_[scene.target_].hdr_;
    const bool  reuse =
        previous && previous->image_ && previous->size_ == size && previous->hdr_ == hdr;
    const auto layer = static_cast<unsigned>(frame.targets_.size());
    // The retained layer lets later Compose and PNG exports apply their current stack to raw
    // beauty.
    frame.targets_.push_back(
        {.size_        = size,
         .image_       = reuse ? previous->image_ : std::make_shared<const std::byte>(),
         .hdr_         = hdr,
         .initialized_ = reuse});
    frame.passes_.emplace_back(
        ClearPass{
            layer, {0, 0, 0, 0}
    });
    for (std::size_t index = 0; index < groups_.size(); ++index) {
        const auto& group = groups_[index];
        // The first mask was needed before beauty. Later groups can reuse it only after
        // the previous contour finishes sampling it, so distinct styles do not grow VRAM use.
        if (index != 0) {
            AppendMask(frame, scene, group);
        }
        // Cap the physical footprint so even a very large logical width uses a bounded kernel.
        const auto  width = std::min(group.style_.width_ * scene.pixel_ratio_, 32.0f);
        const auto& tint  = group.style_.color_;
        frame.passes_.emplace_back(
            OutlinePass{
                .stage_    = OutlinePass::Stage::SOBEL,
                .inputs_   = {*mask_, *mask_, *mask_, *mask_, *mask_},
                .target_   = layer,
                .controls_ = {
                              static_cast<float>(OutlinePass::Stage::SOBEL),
                              1.0f / size.width_,
                              1.0f / size.height_,
                              width, std::max(0.0f, tint.r_),
                              std::max(0.0f, tint.g_),
                              std::max(0.0f, tint.b_),
                              std::min(1.0f, tint.a_)}
        });
    }
    std::erase(frame.occupied_scratch_, *mask_);
    return layer;
}

}  // namespace XOS::Nerion::Detail
