/** @file construction-grid.h
 * @brief Render the same grid as object mode in the coordinates used by SketchHit.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_CONSTRUCTION_GRID_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_CONSTRUCTION_GRID_H

#include "../dashboard/construction-grid.h"
#include "workplane.h"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>

namespace XOS::Sr3d::Detail {
inline void
ConfigureWorkplaneGrid(Nerion::Coordinate& grid, const Workplane& work, glm::dvec3 origin) {
    ConfigureGrid(grid);
    // The parent already carries the object's transform and residual. Subtract the
    // source center in double precision before converting to the renderer's units.
    const auto      frame = work.OffsetFrame();
    const glm::mat4 transform{
        glm::vec4(frame.u_, 0.f),
        glm::vec4(frame.v_, 0.f),
        glm::vec4(frame.Normal(), 0.f),
        glm::vec4(frame.origin_ - origin, 1.f)};
    std::array<float, 16> matrix;
    std::copy_n(glm::value_ptr(transform), matrix.size(), matrix.begin());
    grid.matrix_ = matrix;
    if (work.source_ == PlaneSource::YZ) {
        grid.x_color_ = grid.y_color_;
    }
    if (work.source_ == PlaneSource::XZ || work.source_ == PlaneSource::YZ) {
        grid.y_color_ = grid.z_color_;
    }
}
}
#endif
