/**
 * @file raster-bounds.h
 * @brief Integer pixel bounds for clipping raster geometry.
 */

#ifndef XOS_PICASSO_GEOMETRY_RASTER_BOUNDS_H
#define XOS_PICASSO_GEOMETRY_RASTER_BOUNDS_H

#include "pixel-rect.h"
#include "trapezoid.h"

#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Pixel rectangle used by raster-local geometry operations.
 */
using RasterBounds = PixelRect;

/**
 * @brief Clips an integer-aligned rectangle with wide arithmetic for endpoints.
 * @param x Requested left edge.
 * @param y Requested top edge.
 * @param width Requested width.
 * @param height Requested height.
 * @param targetWidth Width of the enclosing image.
 * @param targetHeight Height of the enclosing image.
 * @return Half-open clipped bounds, or empty bounds.
 */
[[nodiscard]] RasterBounds
ClipRectangle(int x, int y, int width, int height, int targetWidth, int targetHeight) noexcept;

/**
 * @brief Determines the enclosing visible pixel bounds from sorted trapezoids.
 * @param spans Trapezoids ordered by bands of ascending y.
 * @param clip Pixel bounds in the same coordinate system as the trapezoids.
 * @return Bounds of the trapezoid union after clipping, or empty bounds.
 */
[[nodiscard]] RasterBounds ClipTrapezoids(
    std::span<const Trapezoid> spans,
    RasterBounds               clip) noexcept;

}

#endif
