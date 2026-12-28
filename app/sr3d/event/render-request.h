/**
 * @file render-request.h
 * @brief Borrow a clean document view for one synchronous readback or trace submission.
 */
#ifndef APP_SR3D_EVENT_RENDER_REQUEST_H
#define APP_SR3D_EVENT_RENDER_REQUEST_H
#include "components/nerion/core/pixel-size.h"
#include <functional>

namespace XOS::Nerion {
class Scene;
class Camera;
}

namespace XOS::Sr3d::Detail {

/** @brief Only the owning dashboard may answer. Scene references expire on return. */
struct RenderRequest {
    std::function<void(const Nerion::Scene&, const Nerion::Camera&, Nerion::PixelSize)> submit_;
};
}
#endif
