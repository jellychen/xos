/**
 * @file view-fit.h
 * @brief Share lens geometry between drawing, framing and pointer-relative zoom.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_FIT_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_FIT_H

#include "../base/metrics.h"
#include "app/sr3d/event/basis.h"
#include "app/sr3d/model/camera-lens.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::Sr3d::Detail {

/** @brief Compensate an eye distance of orbit / weight at the orbit target. */
[[nodiscard]] inline float ProjectionFov(float angle, float weight) noexcept {
    if (weight == 1.f) return angle;
    constexpr double halfDegree = std::numbers::pi / 360.;
    return float(std::atan(std::tan(angle * halfDegree) * weight) / halfDegree);
}

/**
 * @brief Fractional composition shift and fitted near-plane distance.
 */
inline constexpr float kViewDrop  = .03f;
inline constexpr float kNearPlane = .1f;

/**
 * @brief Limit accumulated white coverage as the projected cage becomes dense.
 * @param spacing Approximate edge spacing in logical points.
 * @return Opacity multiplier, continuous and strictly positive even at maximum zoom out.
 */
[[nodiscard]] constexpr float WireVisibility(float spacing) noexcept {
    /*
     * Line coverage grows inversely with spacing. Vertex clusters at grazing
     * angles approach area coverage, so attenuate the densest portion faster.
     */
    const float t = std::clamp(spacing * .25f, .095f, 1.f);
    return t * (.25f + .75f * t);
}

/**
 * @brief Compute the cursor's offset on the unscaled target plane.
 * @param x Pointer x relative to the viewport, in logical points.
 * @param y Pointer y relative to the viewport, in logical points.
 * @param width Positive viewport width.
 * @param height Positive viewport height.
 * @param fit Scene units per fitted unit.
 * @param span Short side of the lens at the fitted radius.
 * @return Offset along screen right and up per unit orbit radius.
 */
[[nodiscard]] inline std::array<float, 2> ZoomAnchor(
    float x,
    float y,
    float width,
    float height,
    float fit,
    float span = kFrameSpan) noexcept {
    const float unit = fit * span / std::min(width, height);
    return {(x - .5f * width) * unit, ((.5f + kViewDrop) * height - y) * unit};
}

/**
 * @brief Fit every corner of the world box while retaining heading, pole and roll.
 * @param from Current free camera.
 * @param bounds Finite world minimum and maximum, including a point selection.
 * @param width Positive canvas width.
 * @param height Positive canvas height.
 * @param fit Positive world units per fitted unit.
 * @param perspective Include the near side of the box when fitting a perspective lens.
 * @param span Short side of the lens at the fitted radius.
 * @return New orbit pivot and magnification, leaving space around the selection.
 */
[[nodiscard]] inline OrbitPose FittedPose(
    const OrbitPose&                           from,
    const std::array<std::array<float, 3>, 2>& bounds,
    float                                      width,
    float                                      height,
    float                                      fit,
    bool                                       perspective,
    float                                      span = kFrameSpan) noexcept {
    auto       result = from;
    const auto basis  = BasisFor(from);
    for (int i = 0; i < 3; ++i) {
        result.target_[i] = std::lerp(bounds[0][i], bounds[1][i], .5f);
    }

    /*
     * Reserve space for the transform handles on either side. The near half of a deep
     * selection projects larger than its center. Fit that side before setting the zoom.
     */
    constexpr float kHalfCoverage = .34f;
    constexpr float kDock         = kCanvasInset + kToolbarHeight + 12;
    constexpr float kGizmo        = kCanvasInset + kGizmoSize + 4;
    const float     bottom        = (.5f - kViewDrop) * height;
    const float     halfY  = std::clamp(bottom - kDock, .2f * height, kHalfCoverage * height);
    const float     top    = (.5f + kViewDrop) * height - halfY;
    const float     inset  = top < kGizmo ? kGizmo : kDock;
    const float     halfX  = std::clamp(.5f * width - inset, .2f * width, kHalfCoverage * width);
    const float     unit   = fit * span / std::min(width, height);
    float           radius = 0;
    float           projectedExtent = 0;
    float           depthExtent     = 0;
    for (int corner = 0; corner < 8; ++corner) {
        float x = 0, y = 0, depth = 0;
        for (int i = 0; i < 3; ++i) {
            const float d = bounds[(corner >> i) & 1][i] - result.target_[i];
            x += d * basis.right_[i];
            y += d * basis.up_[i];
            depth += d * basis.eye_[i];
        }
        const float plane = std::max(std::abs(x) / halfX, std::abs(y) / halfY) / unit;
        if (perspective) {
            /*
             * The near clip plane scales with radius. Even an edge viewed end-on
             * must retain positive depth at the camera-facing endpoint.
             */
            const float projected = plane + depth / (fit * kEyeDistance);
            const float clearance = depth / (fit * (kEyeDistance - 2 * kNearPlane));
            radius                = std::max({radius, projected, clearance});
        } else {
            radius = std::max(radius, plane);
            projectedExtent = std::max({projectedExtent, std::abs(x), std::abs(y)});
            depthExtent = std::max(depthExtent, std::abs(depth));
        }
    }

    /*
     * A single vertex and an orthographic edge viewed end-on project to a point.
     * Keep nearby context even with rounding at the negative pole.
     */
    if (bounds[0] == bounds[1] ||
        (!perspective && projectedExtent <= 4.f * std::numeric_limits<float>::epsilon() * depthExtent)) {
        radius = std::min(from.radius_, .125f);
    }
    result.radius_ = std::clamp(radius, OrbitPose::kMinRadius, OrbitPose::kMaxRadius);
    return result;
}

}

#endif
