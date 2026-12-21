/**
 * @file physical.h
 * @brief Define photographic controls in millimetres, metres and seconds.
 */

#ifndef NXR_NERION_RENDER_SCENE_CAMERA_PHYSICAL_H
#define NXR_NERION_RENDER_SCENE_CAMERA_PHYSICAL_H

#include "perspective.h"

namespace XOS::Nerion {

/**
 * @brief Perspective camera with a circular entrance pupil and planar focus.
 * @details One world unit equals one metre. The initial pose looks along negative Z.
 * Exposure is manual until SetExposure is called. Aperture always controls depth of field.
 */
class PhysicalCamera final : public PerspectiveCamera {
public:

    /**
     * @brief Frame the full sensor and focus ten metres ahead at f/2.8.
     * @param focalLength Lens focal length in millimetres.
     * @param sensorWidth Active sensor width in millimetres.
     * @param sensorHeight Active sensor height in millimetres.
     * @param nearPlane Positive near clipping distance in metres.
     * @param farPlane Far clipping distance in metres.
     * @throws std::invalid_argument For invalid optics or clipping distances.
     */
    explicit PhysicalCamera(
        float focalLength  = 50,
        float sensorWidth  = 36,
        float sensorHeight = 24,
        float nearPlane    = 0.01f,
        float farPlane     = 2000);

    /**
     * @brief Change the sensor and preserve the current focal length.
     * @param width Positive width in millimetres.
     * @param height Positive height in millimetres.
     * @throws std::invalid_argument If the resulting projection cannot be represented.
     */
    void SetSensorSize(float width, float height);

    /**
     * @brief Change the f-number used for both light collection and lens sampling.
     * @param fStop Finite positive ratio of focal length to pupil diameter.
     * @throws std::invalid_argument For invalid ratios.
     */
    void SetAperture(float fStop);

    /**
     * @brief Set the axial distance of the plane in sharp focus.
     * @param metres Positive finite distance along the camera's viewing direction.
     * @throws std::invalid_argument For invalid distances.
     */
    void SetFocusDistance(float metres);

    /**
     * @brief Set photographic exposure for the display transform.
     * @param seconds Shutter time in seconds, without temporal motion blur.
     * @param iso Sensor sensitivity on the arithmetic ISO scale.
     * @param referenceEv Scene calibration in stops. This EV100 gives unit display gain.
     * @throws std::invalid_argument For nonpositive time or sensitivity or nonfinite inputs.
     */
    void SetExposure(float seconds, float iso, float referenceEv = 0);

    /**
     * @brief Measure the current exposure setting at ISO 100.
     * @return Logarithmic exposure value in stops.
     */
    [[nodiscard]] float Ev100() const noexcept;

    /**
     * @brief Report display compensation relative to the scene calibration.
     * @return Gain in stops, zero until photographic exposure is enabled.
     */
    [[nodiscard]] float ExposureStops() const noexcept override;

    /**
     * @brief Resolve the aperture radius and axial focus distance.
     * @param aspect View aspect for cameras with no fixed aspect.
     * @return Radius and distance in world metres.
     */
    [[nodiscard]] glm::vec2 Lens(float aspect) const override;

private:

    /**
     * @brief F-number, shutter duration in seconds and arithmetic ISO sensitivity.
     */
    float f_stop_{2.8f}, shutter_{1.f / 125.f}, iso_{100};

    /**
     * @brief Optional reference exposure value for scene-linear lighting.
     */
    std::optional<float> reference_ev_;
};

}

#endif
