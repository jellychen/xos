/** @file surface-ready.h
 * @brief A completion must match both the exact source and the latest requested operation.
 */
#ifndef APP_SR3D_EVENT_SURFACE_READY_H
#define APP_SR3D_EVENT_SURFACE_READY_H
#include "app/sr3d/model/surface/extrusion.h"
#include "app/sr3d/model/surface/drag-limit.h"

namespace XOS::Sr3d::Detail {
struct SurfaceReady {
    SurfaceVersion            source_;
    SurfaceOperation          op_;
    SurfaceVersion            candidate_;
    std::optional<ToolMotion> motion_;
    SurfaceVersion            moved_;
    RegionExtrusion           extrusion_;
    std::optional<SurfaceDrag> drag_;
    std::optional<double> limit_;
};
}
#endif
