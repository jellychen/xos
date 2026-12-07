/**
 * @file ssr-selection.cc
 * @brief Capture selected mesh coverage in a single depth-tested draw pass.
 */

#include "ssr-selection.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <unordered_set>

namespace XOS::Nerion::Detail {

/**
 * @brief Compare weak owners without keeping expired scene objects alive.
 * @param options Mesh selection from a stack effect.
 * @return Whether the stored mask has the same selection configuration.
 */
bool SsrSelection::Matches(const SsrOptions& options) const noexcept {
    return objects_.has_value() == options.selected_.has_value() &&
           (!objects_ ||
            std::ranges::equal(*objects_, *options.selected_, [](const auto& a, const auto& b) {
                return !a.owner_before(b) && !b.owner_before(a);
            }));
}

/**
 * @brief Retain a binary receiver mask showing the nearest visible triangle.
 * @param frame Submission storing the new mask and mesh draw packets.
 * @param scene Original scene draw range and clip rectangle.
 * @param options Mesh selection to rasterize in white.
 * @param previous Prior compatible image whose attachment can be recycled.
 * @return Raster mask associated with the configured selection.
 */
SsrSelection AppendSsrSelection(
    Frame&              frame,
    const DrawPass&     scene,
    const SsrOptions&   options,
    const SsrSelection* previous) {
    const auto  size  = scene.clip_.Size();
    const bool  reuse = previous && previous->target_.size_ == size;
    FrameTarget mask{
        .size_        = size,
        .image_       = reuse ? previous->target_.image_ : std::make_shared<const std::byte>(),
        .initialized_ = reuse};

    std::unordered_set<const Object3D*> selected;
    if (options.selected_) {
        selected.reserve(options.selected_->size());
        for (const auto& weak : *options.selected_) {
            if (const auto mesh = weak.lock()) {
                selected.insert(mesh.get());
            }
        }
    }

    auto draw    = scene;
    draw.target_ = static_cast<unsigned>(frame.targets_.size());
    draw.first_  = frame.draws_.size();
    frame.targets_.push_back(mask);
    frame.draws_.reserve(draw.first_ + scene.count_);
    for (std::size_t i = scene.first_; i < scene.first_ + scene.count_; ++i) {
        const auto& item = frame.draws_[i];
        // Ground reflectors contribute to the beauty pass, and are hidden from SSR receivers.
        if (item.reflection_depth_ || item.geometry_->Topology() != PrimitiveTopology::TRIANGLES ||
            !item.geometry_->WideLineSegments().empty() ||
            !item.geometry_->PointVertices().empty()) {
            continue;
        }
        // Keep unselected geometry opaque so it hides selected triangles behind it.
        const float value = selected.contains(item.object_) ? 1.0f : 0.0f;
        frame.draws_.push_back(
            {.geometry_  = item.geometry_,
             .material_  = MeshBasicMaterial{{value, value, value, 1}},
             .transform_ = item.transform_,
             .model_     = item.model_,
             .palette_   = item.palette_,
             .morph_     = item.morph_});
    }
    draw.count_       = frame.draws_.size() - draw.first_;
    draw.clear_color_ = {0, 0, 0, 0};
    draw.shadows_     = nullptr;
    draw.environment_.reset();
    draw.transmission_start_.reset();
    draw.screen_lighting_.reset();
    frame.passes_.emplace_back(draw);
    mask.initialized_ = true;
    return {options.selected_, std::move(mask)};
}

}  // namespace XOS::Nerion::Detail
