/**
 * @file coordinate-pass.cc
 * @brief Reduce a camera and its local grid to one immutable fullscreen draw.
 */

#include "pass/coordinate-pass.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Store an sRGB triplet and a screen width in one portable shader register component.
 * @param rgb Low 24 bits contain the authored CSS-style color.
 * @param width Physical stroke width, with zero requesting no coverage.
 * @return Float bits containing RGB and a width in thirtieths of a pixel.
 */
[[nodiscard]] float Stroke(std::uint32_t rgb, float width) noexcept {
    /*
     * Skip high bytes 127 and 128. Either could encode a NaN or a subnormal
     * depending on the red channel. Two denotes a hidden stroke.
     */
    const auto ticks = std::isfinite(width) && width > 0
                           ? std::uint32_t(std::round(std::clamp(width, 0.1f, 8.0f) * 30.0f))
                           : 2u;
    const auto code  = ticks >= 127u ? ticks + 2u : ticks;
    return std::bit_cast<float>((code << 24) | (rgb & 0xffffffu));
}

/**
 * @brief Quantize one opacity to half of an exactly representable 24-bit integer.
 * @param alpha User coverage before the inherited opacity.
 * @param opacity Opacity of the node and its parents.
 * @return Clamped 12-bit coverage.
 */
[[nodiscard]] unsigned Coverage(float alpha, float opacity) noexcept {
    return std::isfinite(alpha)
               ? unsigned(std::round(std::clamp(alpha, 0.0f, 1.0f) * opacity * 4095.0f))
               : 0u;
}

/**
 * @brief Project the view direction onto a plane and crossfade the two adjacent decades.
 * @param eye Local camera position, permuted so that Z is the normal coordinate.
 * @param forward Normalized camera direction in the same order as eye.
 * @param radius Limit for the focus point at a grazing angle.
 * @param pixelSize Local units per logical pixel, at unit depth for perspective.
 * @param ortho A parallel projection keeps its spacing when the camera translates.
 * @return Plane center, fine step and interpolation weight.
 */
[[nodiscard]] glm::vec4 PlaneControls(
    const glm::vec3& eye,
    const glm::vec3& forward,
    float            radius,
    float            pixelSize,
    bool             ortho) noexcept {
    /*
     * A nearly parallel view has no stable intersection. Stay under the camera
     * rather than following an unbounded ray as it crosses the horizon.
     */
    const float travel =
        std::abs(forward.z) > 1e-6f ? std::clamp(-eye.z / forward.z, -radius, radius) : 0.0f;
    const auto center = glm::vec2{eye + travel * forward};

    /*
     * Aim for a visible division every 64 logical pixels. Limit foreshortening
     * near the horizon so a tiny camera tilt cannot switch the entire grid to
     * a coarser scale. Adjacent decades share two exact, origin-anchored steps.
     */
    const float depth  = ortho ? 1.0f : std::abs(eye.z) * (2.0f - std::abs(forward.z));
    const float level  = std::log10(std::max(64.0f * pixelSize * depth, 1e-6f));
    const float base   = std::floor(level);
    const float weight = std::clamp((level - base - 0.15f) / 0.7f, 0.0f, 1.0f);
    return {center, std::pow(10.0f, base), weight * weight * (3 - 2 * weight)};
}

}  // namespace

/**
 * @brief Freeze the local camera ray basis and style for this View's retained paint.
 * @param grid Live construction planes.
 * @param localToView Camera transform including all parents of the grid.
 * @param projection Adjusted zero-to-one perspective or orthographic projection.
 * @param height Logical height of the raster covered by the adjusted projection.
 * @param pixelRatio Physical pixels per logical point.
 * @param opacity Inherited coverage.
 * @return One GPU control block or no work for invisible or degenerate guides.
 */
std::optional<CoordinatePass> CoordinatePass::Prepare(
    const Coordinate& grid,
    const Matrix&     localToView,
    const Matrix&     projection,
    float             height,
    float             pixelRatio,
    float             opacity) noexcept {
    /*
     * Reject inactive guides before requesting readable scene depth. A hidden
     * plane must not change the View's native sample count or raster policy.
     */
    auto radius = grid.max_distance_;
    if (!grid.enabled_ || !(grid.xy_ || grid.xz_ || grid.yz_) || !std::isfinite(radius) ||
        radius <= 0 || !(opacity > 0)) {
        return std::nullopt;
    }

    /*
     * Exclude axes that belong only to hidden planes when deciding whether a
     * transparent grid still needs a pass.
     */
    const auto visible = [](float width) { return std::isfinite(width) && width > 0; };
    const bool hasAxis = (visible(grid.x_width_) && (grid.xy_ || grid.xz_)) ||
                         (visible(grid.y_width_) && (grid.xy_ || grid.yz_)) ||
                         (visible(grid.z_width_) && (grid.xz_ || grid.yz_));
    const auto gridAlpha = visible(grid.grid_width_) ? Coverage(grid.grid_alpha_, opacity) : 0u;
    const auto axisAlpha = hasAxis ? Coverage(grid.axis_alpha_, opacity) : 0u;
    if (!(gridAlpha || axisAlpha) || glm::determinant(localToView) == 0) {
        return std::nullopt;
    }

    /*
     * Preserve off-center frusta. Perspective rays share an origin and vary in
     * direction. Orthographic rays instead share a direction and vary in origin.
     * Their parameter is positive view distance even under nonuniform scaling.
     */
    const auto inverse = Matrix{glm::inverse(glm::dmat4{localToView})};
    const auto eye     = glm::vec3{inverse[3]};
    const auto forward = -glm::vec3{inverse[2]};
    const auto right   = glm::vec3{inverse[0]} / projection[0].x;
    const auto up      = glm::vec3{inverse[1]} / projection[1].y;
    const bool ortho   = projection[3].w != 0;
    const auto offset  = ortho ? -projection[3] : projection[2];
    const auto shift   = offset.x * right + offset.y * up;

    if (grid.cover_view_) {
        // Size the fade in local units, including parent scale. Keep the projected
        // focus within the travel clamp even for a distant orthographic camera.
        const float halfDiagonal = std::max(glm::length(right + up), glm::length(right - up));
        const float speed        = glm::length(forward);
        const auto  expand       = [&](int axis) {
            if (std::abs(forward[axis]) > 1e-6f * speed) {
                const float travel = std::abs(eye[axis] / forward[axis]);
                // Parallel rays stretch the projected footprint by 1 / cos(tilt).
                const float span = (halfDiagonal + glm::length(shift)) *
                                   (ortho ? speed / std::abs(forward[axis]) : travel);
                radius             = std::max({radius, travel * speed, 4.f * span});
            }
        };
        if (grid.xy_) {
            expand(2);
        }
        if (grid.xz_) {
            expand(1);
        }
        if (grid.yz_) {
            expand(0);
        }
    }

    /*
     * Depth is A + B/t in perspective and A + B*t in orthographic views.
     * B is negative only in perspective, including the infinite-far case.
     */
    const auto depthA = ortho ? projection[3].z : -projection[2].z;
    const auto depthB = ortho ? -projection[2].z : projection[3].z;
    const auto unit   = glm::normalize(forward);
    const auto alpha  = float(gridAlpha | (axisAlpha << 12));

    /*
     * Derive the footprint from the same projected raster as the fragment rays.
     * Orthographic scale already includes zoom. Perspective depth is expressed
     * in local units, so convert the ray basis to unit local travel.
     */
    const float pixelSize =
        2.0f * glm::length(up) / (height * (ortho ? 1.0f : glm::length(forward)));

    /*
     * Rotate the two in-plane coordinates to the front for the common plane
     * calculation. A zero fine step selects the uniform skip in the shader.
     */
    const auto plane = [&](bool enabled, const glm::vec3& from, const glm::vec3& direction) {
        return enabled ? PlaneControls(from, direction, radius, pixelSize, ortho) : glm::vec4{0};
    };
    const glm::vec4 palette{
        Stroke(grid.grid_color_, gridAlpha ? grid.grid_width_ * pixelRatio : 0),
        Stroke(grid.x_color_, grid.x_width_ * pixelRatio),
        Stroke(grid.y_color_, grid.y_width_ * pixelRatio),
        Stroke(grid.z_color_, grid.z_width_ * pixelRatio)};
    const std::array<glm::vec4, 8> values{
        glm::vec4{ortho ? eye + shift : eye, depthA},
        glm::vec4{ortho ? forward : forward + shift, depthB},
        glm::vec4{right, radius},
        glm::vec4{up, alpha},
        plane(grid.xy_, eye, unit),
        plane(grid.xz_, {eye.x, eye.z, eye.y}, {unit.x, unit.z, unit.y}),
        plane(grid.yz_, {eye.y, eye.z, eye.x}, {unit.y, unit.z, unit.x}),
        palette};

    /*
     * Never feed a near-singular transform's overflow to GPU derivatives.
     */
    CoordinatePass result;
    result.controls_ = std::bit_cast<decltype(result.controls_)>(values);
    if (!std::ranges::all_of(result.controls_, [](float value) { return std::isfinite(value); })) {
        return std::nullopt;
    }
    return result;
}

}  // namespace XOS::Nerion::Detail
