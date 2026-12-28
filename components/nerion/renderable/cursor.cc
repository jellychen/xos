/**
 * @file cursor.cc
 * @brief Fixed-pixel cursor drawn with one instanced wide-line packet.
 */

#include "cursor.h"
#include "guide-frame.h"

#include <glm/ext/matrix_transform.hpp>

#include <cmath>
#include <numbers>

namespace XOS::Nerion {
namespace {

/**
 * @brief Build four crosshair arms and twelve alternating colored ring segments once.
 * @return Immutable shared unit-radius geometry.
 */
[[nodiscard]] std::shared_ptr<const Geometry> Crosshair() {
    std::vector<LineSegment> segments;
    segments.reserve(16);

    /*
     * Keep the center open, so the marker does not cover the selected point.
     */
    for (float sign : {-1.0f, 1.0f}) {
        segments.push_back({
            {0.625f * sign, 0, 0},
            {1.375f * sign, 0, 0}
        });
        segments.push_back({
            {0, 0.625f * sign, 0},
            {0, 1.375f * sign, 0}
        });
    }

    /*
     * Duplicate colors at both ends so adjacent segments change hue sharply.
     */
    Vec3 start{1, 0, 0};
    for (int i = 1; i <= 12; ++i) {
        const float angle = float(i) * std::numbers::pi_v<float> / 6;
        const Vec3  end   = i == 12 ? Vec3{1, 0, 0} : Vec3{std::cos(angle), std::sin(angle), 0};
        const Color color = i % 2 ? Color{1, 0, 0} : Color{1, 1, 1};
        segments.push_back({start, end, color, color});
        start = end;
    }
    return std::make_shared<Geometry>(std::move(segments));
}

}

/**
 * @brief Construct a passive marker.
 * @param position Initial parent-space position.
 */
Cursor::Cursor(Vec3 position) {
    position_ = position;
}

/**
 * @brief Move the point using ordinary scene translation.
 * @param x Local X.
 * @param y Local Y.
 * @param z Local Z.
 * @return This marker.
 */
Cursor& Cursor::SetPosition(float x, float y, float z) noexcept {
    position_.Set(x, y, z);
    matrix_.reset();
    return *this;
}

/**
 * @brief Project the center only. Use pixel-space offsets for the camera-facing strokes.
 * @param frame View placement and rendering destination.
 * @param opacity Effective scene opacity.
 */
void Cursor::Record(const Detail::GuideFrame& frame, float opacity) const {
    if (!enabled_ || !(radius_ > 0 && std::isfinite(radius_))) {
        return;
    }

    /*
     * Reject points behind the camera before dividing by homogeneous W. Allow
     * partially visible crosshairs whose centers lie just outside the viewport.
     */
    const auto p    = WorldPosition();
    const auto clip = frame.projection_ * glm::vec4{p.x_, p.y_, p.z_, 1};
    if (!(clip.w > 0 && clip.z >= 0 && clip.z <= clip.w)) {
        return;
    }
    auto transform = glm::scale(frame.Placement({0, 0}), glm::vec3{radius_, radius_, 1});
    transform[3]   = {
        clip.x / clip.w, clip.y / clip.w, frame.guide_depth_ ? clip.z / clip.w : .5f, 1};

    /*
     * The shared geometry has no renderer ownership. Each selected device caches
     * its native buffer, with no viewport-dependent vertex upload.
     */
    static const auto kCrosshair = Crosshair();
    LineMaterial      style;
    style.width_         = width_;
    style.vertex_colors_ = true;
    style.antialias_     = true;
    style.fog_           = false;
    style.depth_write_   = frame.guide_depth_;
    style.depth_test_    = frame.guide_depth_;
    frame.Stroke(kCrosshair, transform, style, opacity);
}

}
