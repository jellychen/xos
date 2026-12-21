/**
 * @file box.cc
 * @brief Convert explicit or observed bounds to ordinary line-segment geometry.
 */

#include "box.h"
#include "box-3.h"
#include "segments.h"
#include "../scene-bounds.h"

namespace XOS::Nerion {
namespace {

/**
 * @brief Connect both rectangular faces and their four matching corners.
 * @param box Bounds in the source coordinate system.
 * @param parent Optional parent whose inverse cancels inherited helper transforms.
 * @return A complete line stream, empty for an absent or hidden subject.
 */
std::shared_ptr<const Geometry> Edges(const Box3& box, const Object3D* parent) {
    Detail::Segments edges;
    if (!box.IsEmpty()) {
        const auto lo = box.Minimum();
        const auto hi = box.Maximum();
        /*
         * Consecutive corners wind around a face. The high bit selects its opposite.
         */
        glm::vec3 corners[8];
        for (unsigned i = 0; i < 8; ++i) {
            const Vec3 p{(i + 1) & 2 ? lo.x_ : hi.x_, i & 2 ? lo.y_ : hi.y_, i & 4 ? lo.z_ : hi.z_};
            corners[i] = Detail::HelperVector(p);
        }
        for (unsigned i = 0; i < 4; ++i) {
            const auto next = (i + 1) % 4;
            edges.Add(corners[i], corners[next]);
            edges.Add(corners[i + 4], corners[next + 4]);
            edges.Add(corners[i], corners[i + 4]);
        }
    }
    return edges.Build(parent);
}

}  // namespace

/**
 * @brief Create local box edges in a single line node.
 * @param box Bounds to visualize.
 * @param color Uniform unlit tint.
 */
Box3Helper::Box3Helper(const Box3& box, Color color)
    : Line(Edges(box, nullptr), Detail::HelperMaterial()) {
    material_.color_ = color;
}

/**
 * @brief Publish edges for a changed box.
 * @param box New local bounds.
 */
void Box3Helper::Update(const Box3& box) {
    SetGeometry(Edges(box, nullptr));
}

/**
 * @brief Begin observing an object's world-space bounds.
 * @param object Observed subtree.
 * @param color Uniform edge tint.
 */
BoxHelper::BoxHelper(const std::shared_ptr<const Object3D>& object, Color color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()) {
    material_.color_ = color;
    SetFromObject(object);
}

/**
 * @brief Measure a new subject before publishing its weak binding.
 * @param object Observed subtree or null to clear.
 */
void BoxHelper::SetFromObject(const std::shared_ptr<const Object3D>& object) {
    const auto bounds = object ? SceneBounds::From(*object, this) : std::nullopt;
    SetGeometry(Edges(bounds ? Box3{bounds->minimum_, bounds->maximum_} : Box3{}, Parent()));
    object_ = object;
}

/**
 * @brief Clear obsolete bounds when the subject has been released or hidden.
 */
void BoxHelper::Update() {
    SetFromObject(object_.lock());
}

}  // namespace XOS::Nerion
