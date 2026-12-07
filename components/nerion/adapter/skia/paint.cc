/**
 * @file paint.cc
 * @brief Paint a view without allowing canvas transforms to escape its layer.
 */

#include "paint.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Clear the intermediate to transparent and paint the clipped view in logical units.
 * @param surface Host surface or layer used by the renderer.
 * @param pass Recorded pass data, including the view bounds and render settings.
 */
void PaintSkiaSurface(SkSurface& surface, const SkiaPass& pass) {
    // Native canvas is valid only for the surface's scoped use by the backend.
    auto& canvas = *surface.getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(pass.origin_x_, pass.origin_y_);
    canvas.scale(pass.pixel_ratio_, pass.pixel_ratio_);
    (*pass.painter_)(canvas);
}

}  // namespace XOS::Nerion::Detail
