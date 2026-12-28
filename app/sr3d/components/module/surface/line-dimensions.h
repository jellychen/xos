/** @file line-dimensions.h
 * @brief Readouts follow the exact endpoint that would be placed on the next click.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_LINE_DIMENSIONS_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_LINE_DIMENSIONS_H
#include "spline-draft.h"
#include <format>

namespace XOS::Sr3d::Detail {
inline std::array<std::string, 2> LineDimensions(
    const StrokeInput&        input,
    const SketchPlane&        plane,
    glm::dvec3                last,
    std::optional<glm::dvec3> cursor) {
    std::array<std::string, 2> fields;
    const auto                 delta = input.Target(plane, last, cursor.value_or(last)) - last;
    const bool                 valid = input.Valid() && glm::length(delta) > 1.e-8;
    // Never overwrite a typed lock, its insertion caret, or incomplete input.
    if (input.field_ != 0 && input.values_[0].empty()) {
        fields[0] = valid ? std::format("{:.3f} mm", glm::length(delta)) : "— mm";
    }
    if (input.field_ != 1 && input.values_[1].empty()) {
        const bool planar = valid && std::hypot(delta.x, delta.y) > 1.e-8;
        fields[1] =
            planar ? std::format("{:.2f} °", glm::degrees(std::atan2(delta.y, delta.x))) : "— °";
    }
    return fields;
}
}
#endif
