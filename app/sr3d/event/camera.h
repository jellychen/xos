/**
 * @file camera.h
 * @brief Define the camera snapshot exchanged on a single document's UI thread.
 */

#ifndef APP_SR3D_EVENT_CAMERA_H
#define APP_SR3D_EVENT_CAMERA_H

#include "components/val/value.h"

#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Camera state relative to the original fitted view.
 */
struct OrbitPose {
    /**
     * @brief Degrees around world Z measured from the negative Y direction.
     */
    float heading_ = 60;
    /**
     * @brief Signed angle from the positive world Z axis in degrees.
     */
    float polar_ = 60;
    /**
     * @brief Camera distance divided by the fitted distance.
     */
    float radius_ = 1;
    /**
     * @brief Bounds relative to the fitted distance, independent of camera clipping planes.
     */
    static constexpr float kMinRadius = .01f;
    static constexpr float kMaxRadius = 1000.f;

    /**
     * @brief Decode the asymmetric logarithmic slider with the fitted view at its midpoint.
     * @param zoom Slider fraction from far to near.
     * @return Bounded camera radius.
     */
    [[nodiscard]] static float RadiusAtZoom(float zoom) noexcept;
    /**
     * @brief Convert the live radius to the shared logarithmic slider fraction.
     * @return A value in the closed unit interval.
     */
    [[nodiscard]] float Zoom() const noexcept;
    /**
     * @brief World-space orbit center, initially the intersection of the three axes.
     */
    std::array<float, 3> target_{};
    /**
     * @brief Rotation around the target-to-eye vector in degrees.
     */
    float roll_ = 0;

    /** @brief Signed standard view, or zero in free orbit. Never replaces the saved lens. */
    int axis_view_ = 0;

    /**
     * @brief Compare poses to avoid empty history entries.
     * @param other Second pose.
     * @return Whether both controls are at the same position.
     */
    bool operator==(const OrbitPose& other) const = default;
};

/**
 * @brief Requests from the detached precision panel to the viewport camera.
 */
struct CameraEdit {
    /**
     * @brief One history boundary or one semantic adjustment.
     */
    enum class Kind {
        /**
         * @brief Open a gesture.
         */
        BEGIN,
        /**
         * @brief Request rotation from the press in horizontal turns and vertical half turns.
         */
        DRAG,
        /**
         * @brief Stop at the current pose after a lost capture.
         */
        CANCEL,
        /**
         * @brief Commit the current gesture.
         */
        FINISH,
        /**
         * @brief Replace heading and polar angles in degrees.
         */
        ORIENT,
        /**
         * @brief Set normalized slider zoom.
         */
        ZOOM,
        /**
         * @brief Multiply camera distance.
         */
        STEP,
        /**
         * @brief Restore the world origin and default orientation.
         */
        RESET,
        /**
         * @brief Traverse camera history, nonzero for redo.
         */
        HISTORY,
    };

    /**
     * @brief Operation and up to two scalar arguments in the units above.
     */
    Kind  kind_;
    float value_ = 0;
    float polar_ = 0;
};

/**
 * @brief Publish one complete pose as immutable named fields on the document bus.
 * @details The type identifies the topic. No control or renderer references cross it.
 */
class CameraChanged final {
public:

    /**
     * @brief Store a finite pose with explicit units.
     * @param pose Camera state after applying the gesture.
     */
    explicit CameraChanged(const OrbitPose& pose);
    /**
     * @brief Decode the fixed schema shared by camera consumers.
     * @return The complete pose including its world-space target and roll.
     */
    [[nodiscard]] OrbitPose Read() const;

    /** @brief Read only the temporary view policy without decoding seven camera floats. */
    [[nodiscard]] bool StandardView() const noexcept {
        return data_["axis_view"]->As<int>().value() != 0;
    }

    /**
     * @brief Borrow the read-only object for additional consumers.
     * @return Event-owned fields valid during synchronous delivery.
     */
    [[nodiscard]] const Val::Value& Data() const noexcept {
        return data_;
    }

private:

    /**
     * @brief Validated object built only by the pose constructor.
     */
    Val::Value data_;
};

}

#endif
