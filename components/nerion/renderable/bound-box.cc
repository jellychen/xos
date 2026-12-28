/**
 * @file bound-box.cc
 * @brief Reusable, depth-aware selection edges for the active scene camera.
 */

#include "bound-box.h"
#include "guide-frame.h"
#include "../scene/camera/axes.h"
#include "../scene/object-transform.h"
#include "../scene/scene-bounds.h"

#include <algorithm>
#include <cmath>

namespace XOS::Nerion {

/**
 * @brief Publish the first set of local edges.
 * @param box Initial local bound.
 */
BoundBox::BoundBox(const Box3& box) {
    SetBox(box);
}

/**
 * @brief Build the twelve independent edges once, dropping collapsed dimensions.
 * @param box Local lower and upper corners.
 * @return This guide.
 */
BoundBox& BoundBox::SetBox(const Box3& box) {
    const auto lo    = box.Minimum();
    const auto hi    = box.Maximum();
    const auto equal = [](Vec3 a, Vec3 b) { return a.x_ == b.x_ && a.y_ == b.y_ && a.z_ == b.z_; };
    if (equal(lo, box_.Minimum()) && equal(hi, box_.Maximum())) {
        return *this;
    }

    /*
     * A single bit selects the far endpoint on each dimension. Only start
     * edges at unset bits so that every undirected edge occurs exactly once.
     */
    std::vector<LineSegment> edges;
    if (!box.IsEmpty()) {
        const unsigned flat = unsigned(lo.x_ == hi.x_) | (unsigned(lo.y_ == hi.y_) << 1) |
                              (unsigned(lo.z_ == hi.z_) << 2);
        const auto corner = [&](unsigned i) {
            return Vec3{i & 1 ? hi.x_ : lo.x_, i & 2 ? hi.y_ : lo.y_, i & 4 ? hi.z_ : lo.z_};
        };
        edges.reserve(12);
        for (unsigned i = 0; i < 8; ++i) {
            for (unsigned bit : {1u, 2u, 4u}) {
                if (!(i & bit) && !((i | bit) & flat)) {
                    edges.push_back({corner(i), corner(i | bit)});
                }
            }
        }
    }
    geometry_ = edges.empty() ? nullptr : std::make_shared<Geometry>(std::move(edges));
    box_      = box;
    return *this;
}

/**
 * @brief Return to the original symmetric bound.
 * @return This guide.
 */
BoundBox& BoundBox::SetDefaultBox() {
    return SetBox({
        {-1, -1, -1},
        { 1,  1,  1}
    });
}

/**
 * @brief Measure visible base geometry only when requested by the owner.
 * @param object Subtree to measure.
 * @return This guide, cleared when the subtree is empty.
 */
BoundBox& BoundBox::SetFromObject(const Object3D& object) {
    const auto bounds = SceneBounds::From(object, this);
    return SetBox(bounds ? Box3{bounds->minimum_, bounds->maximum_} : Box3{});
}

/**
 * @brief Keep dash spacing stable at the center and clip edges on the selected GPU.
 * @param frame View projection and ordered draws.
 * @param opacity Control opacity inherited through the scene.
 */
void BoundBox::Record(const Detail::GuideFrame& frame, float opacity) const {
    if (!enabled_ || !geometry_ ||
        !(dash_size_ > 0 && gap_size_ >= 0 && std::isfinite(dash_size_ + gap_size_))) {
        return;
    }

    /*
     * The line shader clips each centerline against the near plane before
     * dividing by W. Keep all original edges while the eye crosses the box.
     */
    const auto& view   = frame.view_;
    const auto& eye    = view.pose_.eye_;
    const auto  world  = Detail::WorldTransform(*this);
    const auto  point  = box_.Center();
    const auto  center = glm::vec3{
        world * glm::vec4{point.x_, point.y_, point.z_, 1}
    };
    const auto  offset = center - glm::vec3{eye.x_, eye.y_, eye.z_};
    const auto  depth  = glm::dot(offset, Detail::CameraAxes(view.pose_)[2]);
    const float ratio  = view.orthographic_ ? 1 : view.near_ / std::max(depth, view.near_);
    const float scale  = glm::length(glm::vec3{world[1]});
    const float pixels = ratio * scale * view.size_.y_ / (view.bounds_[3] - view.bounds_[2]);
    if (!(pixels > 0 && std::isfinite(pixels))) {
        return;
    }

    /*
     * Both draws share one segment buffer. Complementary comparisons classify
     * fragments using scene depth. In a dedicated guide view only the
     * visible stroke participates in mutual depth occlusion.
     */
    LineMaterial style;
    style.antialias_     = true;
    style.dashed_        = gap_size_ > 0;
    style.dash_size_     = dash_size_;
    style.gap_size_      = gap_size_;
    style.dash_scale_    = pixels;
    style.width_         = width_;
    style.fog_           = false;
    style.depth_write_   = frame.guide_depth_;
    const auto transform = frame.projection_ * world;
    if (!frame.guide_depth_ && hidden_color_.a_ > 0) {
        style.color_      = hidden_color_;
        style.depth_func_ = DepthFunction::GREATER;
        frame.Stroke(geometry_, transform, style, opacity);
    }
    if (color_.a_ > 0) {
        style.color_      = color_;
        style.depth_func_ = DepthFunction::LESS_EQUAL;
        frame.Stroke(geometry_, transform, style, opacity);
    }
}

}
