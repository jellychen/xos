/**
 * @file control-state.h
 * @brief Shared projection, input state and view-local triangle submission.
 */

#ifndef NXR_RENDERABLE_CONTROL_STATE_H
#define NXR_RENDERABLE_CONTROL_STATE_H

#include "control-drag.h"
#include "../adapter/draw.h"
#include "../core/spatial/ray.h"
#include "../scene/query/intersection.h"

#include <mutex>

namespace XOS::Nerion::Detail {

/**
 * @brief Shared control state. Never retains the selected subtree or a live camera.
 */
class ControlState final {
public:

    /**
     * @brief Weak selection and current handle family, highlight, logical radius and input gate.
     */
    bool                    external_{};
    std::weak_ptr<Object3D> target_;
    Transformer::Mode       mode_{Transformer::Mode::ALL};
    ControlHandle           hover_{};
    float                   radius_{100};
    bool                    enabled_{true};
    /** @brief Logical radius reserved for a symbol at the selected pivot. */
    float                   clearance_{};

    /**
     * @brief A single captured gesture, shared by mouse, touch and pen input.
     */
    std::optional<ControlDrag> drag_;

    /**
     * @brief Resolve visibility and the projected handle frame for drawing and picking.
     * @param control Scene node owning this state.
     * @param view Current camera projection.
     * @param layout Receives the logical handle geometry on success.
     * @return True for a valid projected selection.
     */
    [[nodiscard]] bool
    Resolve(const EditorControl& control, const CameraViewport& view, ControlLayout& layout) const;

    /**
     * @brief Pick a world ray on the same camera-facing plane as the handle display.
     * @param control Candidate transformer.
     * @param view Camera with logical dimensions.
     * @param ray Normalized world ray.
     * @return The selected operation, pivot-plane point and distance, or no hit.
     */
    [[nodiscard]] static std::optional<RayIntersection>
    Intersect(const EditorControl& control, const CameraViewport& view, const Ray& ray);

    /**
     * @brief Submit one transparent handle batch with the current guide depth policy.
     * @param control Visible transformer from scene traversal.
     * @param frame Camera projection and destination packets.
     * @param opacity Inherited control opacity.
     */
    static void Append(const EditorControl& control, const GuideFrame& frame, float opacity);

private:

    /**
     * @brief Synchronize immutable snapshot replacement if separate views record concurrently.
     * At most one shape and one material are retained, independent of the number of edits.
     */
    std::mutex                      mutex_;
    ControlPaths                    cached_;
    std::shared_ptr<const Geometry> geometry_;
    float                           opacity_{-1};
    bool                            guide_depth_{};
    DrawMaterial                    material_;
};

}

#endif
