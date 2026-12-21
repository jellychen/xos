/**
 * @file array.cc
 * @brief Connect the camera array to the retained view compositor.
 */

#include "array.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Reject an absent scene at construction time.
 * @param scene Shared source for each child viewport.
 * @throws std::invalid_argument If scene is null.
 */
ArrayCamera::ArrayCamera(const std::shared_ptr<const Scene>& scene) : scene_(scene) {
    if (!scene) {
        throw std::invalid_argument("ArrayCamera requires a scene");
    }
}

/**
 * @brief Validate and configure a view before publishing it in composition order.
 * @param camera Shared projection for this viewport.
 * @param viewport Rectangle relative to the array.
 * @return Attached view with its own render target and effects.
 * @throws std::invalid_argument If the camera or rectangle cannot be used.
 */
std::shared_ptr<SceneView> ArrayCamera::AddCamera(
    const std::shared_ptr<const Camera>& camera,
    Rect                                 viewport) {
    if (!viewport.IsValid() || viewport.width_ <= 0 || viewport.height_ <= 0) {
        throw std::invalid_argument("Camera viewport requires finite positive dimensions");
    }
    auto view = std::make_shared<SceneView>(scene_, camera);
    view->SetBounds(viewport);
    AppendChild(view);
    return view;
}

}  // namespace XOS::Nerion
