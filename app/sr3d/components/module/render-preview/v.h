/**
 * @file v.h
 * @brief Aspect-preserving display of an in-progress or final still.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_PREVIEW_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_PREVIEW_V_H
#include "../base/base.h"
#include "components/nerion/core/image.h"

namespace XOS::Sr3d::Detail {
/** @brief Display immutable frame pixels until the next progress update. */
[[nodiscard]] Node RenderPreview(const std::shared_ptr<const Nerion::Image>& frame, int percent);
}
#endif
