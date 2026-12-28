/**
 * @file sculpt-catalog.h
 * @brief Resolve the same engine tools for the editor and the factory comparison.
 */
#ifndef APP_SR3D_MODEL_SCULPT_CATALOG_H
#define APP_SR3D_MODEL_SCULPT_CATALOG_H
#include "components/turbo-shape/sculpter/brushes/catalog.h"
#include "components/turbo-shape/sculpter/stroke/pressure.h"
#include <array>

namespace XOS::Sr3d::Detail {
using SculptTool = TS::Sculpter::Tool;
/** @brief Stable document and command IDs, independent of preset names or the installed locale. */
inline constexpr std::array kBrushes{
    SculptTool::SMOOTH,
    SculptTool::FILL,
    SculptTool::SCRAPE,
    SculptTool::GRAB,
    SculptTool::PINCH,
    SculptTool::RELAX_SLIDE,
    SculptTool::DRAW,
    SculptTool::CLAY,
    SculptTool::CLAY_STRIPS,
    SculptTool::CLAY_THUMB,
    SculptTool::INFLATE,
    SculptTool::BLOB,
    SculptTool::LAYER,
    SculptTool::PLATEAU,
    SculptTool::FLATTEN,
    SculptTool::TRIM,
    SculptTool::SCRAPE_MULTIPLANE,
    SculptTool::DENSITY,
    SculptTool::CREASE,
    SculptTool::CREASE_SHARP,
    SculptTool::DRAW_SHARP,
    SculptTool::RELAX_PINCH,
    SculptTool::SHARPEN,
    SculptTool::SMEAR,
    SculptTool::ERASE_DISPLACEMENT,
    SculptTool::SMEAR_DISPLACEMENT,
    SculptTool::BOUNDARY,
    SculptTool::ELASTIC_GRAB,
    SculptTool::ELASTIC_SNAKE_HOOK,
    SculptTool::GRAB_2D,
    SculptTool::GRAB_SILHOUETTE,
    SculptTool::NUDGE,
    SculptTool::POSE,
    SculptTool::PULL,
    SculptTool::SNAKE_HOOK,
    SculptTool::THUMB,
    SculptTool::TWIST,
    SculptTool::MASK,
    SculptTool::FACE_SET_PAINT,
    SculptTool::AIRBRUSH,
    SculptTool::BLEND_HARD,
    SculptTool::BLEND_SOFT,
    SculptTool::BLEND_SQUARE,
    SculptTool::BLUR,
    SculptTool::PAINT_BLEND,
    SculptTool::PAINT_HARD,
    SculptTool::PAINT_HARD_PRESSURE,
    SculptTool::PAINT_SOFT,
    SculptTool::PAINT_SOFT_PRESSURE,
    SculptTool::PAINT_SQUARE,
    SculptTool::BEND_BOUNDARY_CLOTH,
    SculptTool::BEND_TWIST_CLOTH,
    SculptTool::DRAG_CLOTH,
    SculptTool::EXPAND_CONTRACT_CLOTH,
    SculptTool::GRAB_CLOTH,
    SculptTool::GRAB_PLANAR_CLOTH,
    SculptTool::GRAB_RANDOM_CLOTH,
    SculptTool::INFLATE_CLOTH,
    SculptTool::PINCH_FOLDS_CLOTH,
    SculptTool::PINCH_POINT_CLOTH,
    SculptTool::PUSH_CLOTH,
    SculptTool::STRETCH_MOVE_CLOTH,
    SculptTool::TWIST_BOUNDARY_CLOTH};

/**
 * @brief Use the same tablet curve for the cursor, mirror guides and mesh samples.
 * @param index Stable brush ID.
 * @param pressure Clamped tablet force.
 * @return Fraction of the configured screen radius.
 */
[[nodiscard]] inline double RadiusScale(int index, double pressure) noexcept {
    const auto tool = index >= 0 && static_cast<size_t>(index) < kBrushes.size() ? kBrushes[index]
                                                                                 : SculptTool::DRAW;
    return TS::Sculpter::RadiusScale(tool, pressure);
}
}
#endif
