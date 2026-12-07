/**
 * @file paint.h
 * @brief Applies the compositor's coordinate transform to a native Skia surface.
 */

#ifndef NXR_ADAPTER_SKIA_PAINT_H
#define NXR_ADAPTER_SKIA_PAINT_H

#include "../pass/skia-pass.h"

class SkSurface;

namespace XOS::Nerion::Detail {

/**
 * @brief Clear the intermediate to transparent and paint the clipped view in logical units.
 */
void PaintSkiaSurface(SkSurface& surface, const SkiaPass& pass);

}  // namespace XOS::Nerion::Detail
#endif
