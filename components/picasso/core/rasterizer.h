/**
 * @file rasterizer.h
 * @brief Internal pixel painting operations for the public Canvas.
 */

#ifndef XOS_PICASSO_CORE_RASTERIZER_H
#define XOS_PICASSO_CORE_RASTERIZER_H

#include "blend-operator.h"
#include "gradient.h"
#include "../geometry/antialias.h"
#include "../geometry/fill-rule.h"
#include "../geometry/path.h"
#include "../geometry/raster-bounds.h"
#include "../geometry/rect.h"
#include "../images/image.h"
#include "../images/image-sampler.h"

namespace XOS::Picasso::Detail {

class CoverageCache;

/**
 * @brief Blends a solid rectangle into an image.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param rectangle Geometry in device coordinates.
 * @param color Premultiplied ARGB source.
 * @param operation Compositing operator.
 * @param antialias Coverage mode.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFillRectangle(
    Image&        image,
    RasterBounds  bounds,
    Rect          rectangle,
    std::uint32_t color,
    BlendOperator operation,
    Antialias     antialias,
    unsigned      opacity = 255);

/**
 * @brief Paints rectangle coverage directly with a device-space gradient.
 * @param image Destination raster.
 * @param bounds Visible clip in raster pixels.
 * @param rectangle Rectangle in raster coordinates.
 * @param gradient Unmapped gradient sampled in root device coordinates.
 * @param operation Blend operator.
 * @param antialias Coverage sampling mode.
 * @param opacity Paint coverage multiplier.
 * @param origin Root coordinates of the raster's first pixel.
 */
void RasterFillRectangle(
    Image&          image,
    RasterBounds    bounds,
    Rect            rectangle,
    const Gradient& gradient,
    BlendOperator   operation,
    Antialias       antialias,
    unsigned        opacity,
    Point           origin);

/**
 * @brief Blends a pixel-aligned rectangle using clipped wide integer arithmetic.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param x Horizontal origin in image pixels.
 * @param y Vertical origin in image pixels.
 * @param width Horizontal extent.
 * @param height Vertical extent.
 * @param color Premultiplied ARGB source.
 * @param operation Compositing operator.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFillRectangle(
    Image&        image,
    RasterBounds  bounds,
    int           x,
    int           y,
    int           width,
    int           height,
    std::uint32_t color,
    BlendOperator operation,
    unsigned      opacity = 255);

/**
 * @brief Blends a solid path into an image.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Geometry in device coordinates.
 * @param color Premultiplied ARGB source.
 * @param rule Fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage mode.
 * @param tolerance Curve approximation in device pixels.
 * @param opacity Coverage multiplier from 0 to 255.
 * @param cache Optional cache for this canvas.
 * @param translation Integer offset for geometry reused in its original coordinates.
 */
void RasterFill(
    Image&         image,
    RasterBounds   bounds,
    const Path&    path,
    std::uint32_t  color,
    FillRule       rule,
    BlendOperator  operation,
    Antialias      antialias,
    double         tolerance,
    unsigned       opacity     = 255,
    CoverageCache* cache       = nullptr,
    Point          translation = {});

/**
 * @brief Blends a path painted with a gradient sampled at pixel centers.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Geometry in device coordinates.
 * @param gradient Source in device coordinates.
 * @param rule Fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage mode.
 * @param tolerance Curve approximation in device pixels.
 * @param opacity Coverage multiplier from 0 to 255.
 * @param origin Offset from raster-local sample coordinates to root device space.
 * @param cache Optional cache for this canvas.
 * @param translation Integer offset for geometry reused in its original coordinates.
 * @param gradientMap Inverse mapping to gradient coordinates, or null for device sampling.
 */
void RasterFill(
    Image&          image,
    RasterBounds    bounds,
    const Path&     path,
    const Gradient& gradient,
    FillRule        rule,
    BlendOperator   operation,
    Antialias       antialias,
    double          tolerance,
    unsigned        opacity     = 255,
    Point           origin      = {},
    CoverageCache*  cache       = nullptr,
    Point           translation = {},
    const Affine*   gradientMap = nullptr);

/**
 * @brief Paints visible geometry from an affine image sampler.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param path Geometry in device coordinates.
 * @param sampler Image source at pixel centers.
 * @param rule Path fill rule.
 * @param operation Compositing operator.
 * @param antialias Coverage sampling mode.
 * @param tolerance Curve approximation in device pixels.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterFill(
    Image&              image,
    RasterBounds        bounds,
    const Path&         path,
    const ImageSampler& sampler,
    FillRule            rule,
    BlendOperator       operation,
    Antialias           antialias,
    double              tolerance,
    unsigned            opacity = 255);

/**
 * @brief Composites an image at integer coordinates without sampling or geometry allocation.
 * @param image Destination image.
 * @param bounds Raster bounds after integer clipping.
 * @param source Distinct source image.
 * @param x Left coordinate in device pixels.
 * @param y Top coordinate in device pixels.
 * @param operation Compositing operator.
 * @param opacity Coverage multiplier from 0 to 255.
 */
void RasterBlit(
    Image&        image,
    RasterBounds  bounds,
    const Image&  source,
    int           x,
    int           y,
    BlendOperator operation,
    unsigned      opacity = 255);

}

#endif
