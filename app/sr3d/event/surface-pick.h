/** @file surface-pick.h
 * @brief Selection of a single native element or an empty hit.
 */
#ifndef APP_SR3D_EVENT_SURFACE_PICK_H
#define APP_SR3D_EVENT_SURFACE_PICK_H
#include "app/sr3d/model/surface/operation.h"

namespace XOS::Sr3d::Detail {
struct SurfacePick {
    SurfaceDomain                 domain_{};
    uint32_t                      piece_{}, id_{};
    bool                          toggle_{};
    std::optional<SurfaceProfile> profile_{};
    std::optional<glm::dvec2>     point_{};
    std::optional<double>         parameter_{};
    std::optional<size_t>         stroke_index_{};
    std::optional<uint32_t>       pole_index_{};
    std::optional<glm::dvec3>     pole_position_{};
    double                        height_{};
    bool                          close_stroke_{}, region_{}, object_snap_{};
    std::optional<bool>           flip_arc_;
    std::optional<glm::dvec3>     extrude_point_, extrude_from_;
    bool                          operator==(const SurfacePick&) const = default;
};
}
#endif
