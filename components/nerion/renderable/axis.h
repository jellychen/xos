/**
 * @file axis.h
 * @brief Editable directed segment with independently movable endpoints.
 */

#ifndef NXR_RENDERABLE_AXIS_H
#define NXR_RENDERABLE_AXIS_H

#include "editor-control.h"

namespace XOS::Nerion {

namespace Detail {
struct ControlDrag;
}

/**
 * @brief Create an editable vector with scene.CreateChild<Axis>(start, target).
 * @details Coordinates are local to this node. Drag an endpoint to edit it or the
 * shaft to translate both. SetSize controls the logical endpoint diameter.
 */
class Axis final : public EditorControl {
public:

    /**
     * @brief Initialize a directed segment and ten-pixel endpoint handles.
     * @param start Local start, yellow by default.
     * @param target Local end, green by default.
     */
    explicit Axis(Vec3 start = {}, Vec3 target = {3, 0, 0});

    /**
     * @brief Replace both endpoints, terminating any preview.
     * @param start Local start.
     * @param target Local end.
     * @return This axis.
     */
    Axis& SetData(Vec3 start, Vec3 target);

    /**
     * @brief Move the start while keeping the target fixed.
     * @param start New local start.
     * @return This axis.
     */
    Axis& SetStart(Vec3 start);

    /**
     * @brief Move the target while keeping the start fixed.
     * @param target New local end.
     * @return This axis.
     */
    Axis& SetTarget(Vec3 target);

    /**
     * @brief Read the current start, including any live drag preview.
     * @return Node-local start.
     */
    [[nodiscard]] Vec3 GetStart() const noexcept {
        return start_;
    }

    /**
     * @brief Read the current endpoint, including any live drag preview.
     * @return Node-local end.
     */
    [[nodiscard]] Vec3 GetTarget() const noexcept {
        return target_;
    }

private:

    /**
     * @brief Apply previews without recursively cancelling capture through a setter.
     */
    friend struct Detail::ControlDrag;

    /**
     * @brief Ordered local positions. Equal endpoints retain a single draggable handle.
     */
    Vec3 start_;
    Vec3 target_;
};

}

#endif
