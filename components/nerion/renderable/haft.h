/**
 * @file haft.h
 * @brief One-dimensional position handle along an authored normal.
 */

#ifndef NXR_RENDERABLE_HAFT_H
#define NXR_RENDERABLE_HAFT_H

#include "editor-control.h"

namespace XOS::Nerion {

/**
 * @brief Create a normal handle with scene.CreateChild<Haft>(position, direction).
 * @details The ball is thirty logical pixels from the base before foreshortening.
 * Dragging translates this node along its local Z axis. Read position_ on CHANGE
 * to apply the updated position to the edited feature.
 */
class Haft final : public EditorControl {
public:

    /**
     * @brief Initialize the origin and the normal.
     * @param position Starting pivot in parent coordinates.
     * @param direction Nonzero direction in parent coordinates.
     */
    explicit Haft(Vec3 position = {}, Vec3 direction = {0, 0, 1});

    /** @brief Draw a constant screen-length yellow slider with a fine extension line. */
    bool guide_{};
    /** Place the ball at the pivot with a short stem on either side. */
    bool centered_{};
    /** @brief Allow a head-on ball to drag along its normal with vertical input. */
    bool depth_drag_{};

    /**
     * @brief Place the shaft with its local positive Z axis along direction.
     * @param position Pivot in parent coordinates.
     * @param direction Desired shaft direction.
     * @return This handle.
     * @throws std::invalid_argument For invalid coordinates or a zero-length direction.
     */
    Haft& SetPositionInfo(Vec3 position, Vec3 direction);

    /**
     * @brief Take the translation and Z direction from a column-major placement.
     * @param matrix Parent-local affine matrix. Its scale does not affect the handle size.
     * @return This handle.
     * @throws std::invalid_argument For a nonfinite origin or unusable normal.
     */
    Haft& SetMatrix(const std::array<float, 16>& matrix);
};

}

#endif
