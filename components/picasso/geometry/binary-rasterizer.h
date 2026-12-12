/**
 * @file binary-rasterizer.h
 * @brief Binary path coverage on a fixed subpixel grid.
 */

#ifndef XOS_PICASSO_GEOMETRY_BINARY_RASTERIZER_H
#define XOS_PICASSO_GEOMETRY_BINARY_RASTERIZER_H

#include "rasterize.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Emits full-coverage runs for the selected path interior.
 * @param path Geometry in raster coordinates.
 * @param clip Visible integer bounds.
 * @param rule Fill rule of the path.
 * @param tolerance Cubic flattening tolerance.
 * @param data State passed to the run writer.
 * @param writer Consumer of nonoverlapping pixel regions.
 * @param workspace Optional edge storage borrowed from the drawing canvas.
 */
void RasterizeBinary(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace);

}

#endif
