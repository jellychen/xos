/** @file bridge-handles.h
 * @brief Control handles on the original, untrimmed sources in display coordinates.
 */
#ifndef APP_SR3D_MODEL_SURFACE_BRIDGE_HANDLES_H
#define APP_SR3D_MODEL_SURFACE_BRIDGE_HANDLES_H
#include "model.h"

namespace XOS::Sr3d::Detail {
struct BridgeHandle {
    glm::vec3 point_{}, axis_{};

    [[nodiscard]] glm::vec3 Tip(const BridgeEnd& end) const {
        return point_ + axis_ * float(end.tension_);
    }
};

[[nodiscard]] std::optional<std::array<BridgeHandle, 2>> BridgeHandles(
    const SurfaceModel&     source,
    const SurfaceOperation& op);
}
#endif
