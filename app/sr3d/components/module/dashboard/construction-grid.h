/** @file construction-grid.h
 * @brief Shared adaptive floor and construction-plane guides.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_CONSTRUCTION_GRID_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_CONSTRUCTION_GRID_H

#include "components/nerion/renderable/coordinate.h"

namespace XOS::Sr3d::Detail {
inline constexpr unsigned kGridLayer = 1;

inline constexpr float kGridAlpha = .52f;

/**
 * @brief Initialize the shared floor without changing world axis colors.
 * @param grid Construction guide owned by the viewport scene.
 */
inline void ConfigureGrid(Nerion::Coordinate& grid) {
    grid.layers_.Set(kGridLayer);
    grid.SetPlanes(true, false, false);
    grid.max_distance_ = 6000.f;
    grid.cover_view_   = true;
    grid.grid_width_   = .7f;
    grid.grid_alpha_   = kGridAlpha;
}
}
#endif
