/**
 * @file feather.h
 * @brief Single-sample device-space edge coverage.
 */

#ifndef XOS_PICASSO_XPU_CORE_FEATHER_H
#define XOS_PICASSO_XPU_CORE_FEATHER_H

#include "triangle-stream.h"
#include "../../geometry/path.h"
#include "../../geometry/region.h"
#include "../../geometry/pixel-rect.h"
#include "../../geometry/coverage-workspace.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Build a shared vector ramp where independent half-pixel offsets would overlap.
 * @param stream Borrowed triangle destination and device mapping.
 * @param path Device-space contour after clipping.
 * @param rule Resolved winding convention.
 * @param tolerance Curve flatness in pixels.
 * @param bounds Visible half-open device rectangle.
 * @param smooth Integrate the winding intervals for antialiasing.
 * @param opacity Paint opacity to combine with coverage before source scaling.
 * @param workspace Renderer-owned storage borrowed exclusively for this sweep.
 * @param region Optional disjoint integer bands restricting the visible mesh.
 * @param dx Horizontal displacement of region coordinates into the active attachment.
 * @param dy Vertical displacement of region coordinates into the active attachment.
 * @throws std::bad_alloc On scan or triangle stream allocation failure.
 */
void AppendJoinedFeather(
    const TriangleStream&               stream,
    const Path&                         path,
    FillRule                            rule,
    double                              tolerance,
    PixelRect                           bounds,
    bool                                smooth,
    unsigned                            opacity,
    Picasso::Detail::CoverageWorkspace& workspace,
    const Region*                       region = nullptr,
    int                                 dx     = 0,
    int                                 dy     = 0);

/**
 * @brief Split a fractional rectangle into exact corner, edge and interior coverage.
 * @param output Ordered instance stream.
 * @param bounds Clipped device rectangle.
 * @param width Physical target width.
 * @param height Physical target height.
 * @param color Premultiplied ARGB.
 * @param opacity Paint opacity in units of 1/255.
 * @throws std::bad_alloc On stream allocation failure.
 */
void AppendRectangle(
    std::vector<Instance>& output,
    Picasso::Rect          bounds,
    int                    width,
    int                    height,
    std::uint32_t          color,
    unsigned               opacity);

/**
 * @brief Triangulate the selected interior in device space with optional vertex coverage.
 * @param stream Painter-ordered triangle output and device mapping.
 * @param path Device contours after clipping.
 * @param rule Interior winding convention.
 * @param tolerance Maximum subdivision error in device pixels.
 * @param smooth Whether to generate paired half-pixel offset boundaries.
 * @return Number of emitted vertices, or zero for empty geometry.
 * @throws std::bad_alloc On arena or stream growth failure.
 * @throws std::invalid_argument On invalid subdivision tolerance.
 * @throws std::length_error On tessellation failure or excessive geometry.
 */
[[nodiscard]] int AppendTriangles(
    const TriangleStream& stream,
    const Path&           path,
    FillRule              rule,
    double                tolerance,
    bool                  smooth);

}

#endif
