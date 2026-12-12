/**
 * @file feather.h
 * @brief Single-sample device-space edge coverage.
 */

#ifndef XOS_PICASSO_XPU_GEOMETRY_FEATHER_H
#define XOS_PICASSO_XPU_GEOMETRY_FEATHER_H

#include "instance.h"
#include "../../geometry/path.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Split a fractional rectangle into exact corner, edge and interior coverage.
 * @param output Ordered instance stream.
 * @param bounds Clipped device rectangle.
 * @param width Physical target width.
 * @param height Physical target height.
 * @param color Premultiplied ARGB.
 * @throws std::bad_alloc On stream allocation failure.
 */
void AppendRectangle(
    std::vector<Instance>& output,
    Picasso::Rect          bounds,
    int                    width,
    int                    height,
    std::uint32_t          color);

/**
 * @brief Append nonoverlapping strips with interpolated boundary coverage.
 * @param output Ordered GPU stream.
 * @param path Filled device contours.
 * @param rule Interior rule.
 * @param width Target width in pixels.
 * @param height Target height in pixels.
 * @param color Premultiplied ARGB.
 * @param tolerance Curve error in device pixels.
 * @return True when the mesh is independent of the pixel grid and viewport.
 * @throws std::length_error For excessive subdivision.
 */
bool AppendFeather(
    std::vector<Instance>& output,
    const Picasso::Path&   path,
    Picasso::FillRule      rule,
    int                    width,
    int                    height,
    std::uint32_t          color,
    double                 tolerance);

}

#endif
