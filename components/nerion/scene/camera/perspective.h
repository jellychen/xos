/**
 * @file perspective.h
 * @brief Perspective camera. Use position.Set() and LookAt() to place it, then pass it to a
 * SceneView.
 */

#ifndef NXR_SCENE_CAMERA_PERSPECTIVE_H
#define NXR_SCENE_CAMERA_PERSPECTIVE_H

#include "projection.h"

#include <optional>

namespace XOS::Nerion {

/**
 * @brief Perspective camera. Use position.Set() and LookAt() to place it, then pass it to a
 * SceneView.
 */
class PerspectiveCamera final : public Camera {
public:

    /**
     * @brief Set the vertical field of view in degrees and the near/far planes in world units.
     * @param fov Vertical field of view in degrees.
     * @param nearPlane Positive near distance in world units.
     * @param farPlane Distance greater than nearPlane. Infinity omits the far clip plane.
     * @param aspect Fixed width divided by height, or std::nullopt to follow the View.
     */
    explicit PerspectiveCamera(
        float                fov       = 45.0f,
        float                nearPlane = 0.1f,
        float                farPlane  = 1000.0f,
        std::optional<float> aspect    = std::nullopt);

    /**
     * @brief Return the vertical field of view in degrees.
     */
    [[nodiscard]] float Fov() const noexcept {
        return fov_;
    }

    /**
     * @brief Read the fixed aspect, or an empty value if it follows the View.
     */
    [[nodiscard]] std::optional<float> AspectRatio() const noexcept {
        return aspect_;
    }

    /**
     * @brief Set an authored width-to-height ratio or resume following the View.
     * @param aspect Finite positive ratio, or std::nullopt.
     * @throws std::invalid_argument If the supplied ratio is nonpositive or nonfinite.
     */
    void SetAspectRatio(std::optional<float> aspect);

    /**
     * @copydoc Camera::SetViewOffset
     * @details This also sets the camera aspect to fullWidth / fullHeight, which remains
     *          fixed when ClearViewOffset() restores the full projection.
     */
    void SetViewOffset(
        double fullWidth,
        double fullHeight,
        double x,
        double y,
        double width,
        double height) override;

    /**
     * @brief Set the film size along the larger image axis, in millimeters by default.
     * @param gauge Finite positive size in the same units as SetFilmOffset().
     * @throws std::invalid_argument If the gauge is nonpositive or nonfinite.
     */
    void SetFilmGauge(float gauge);

    /**
     * @brief Shift the optical center horizontally while keeping the camera pose fixed.
     * @param offset Signed shift in film gauge units. Zero centers the projection.
     * @throws std::invalid_argument If the offset is nonfinite.
     */
    void SetFilmOffset(float offset);

    /**
     * @brief Compute near-plane bounds using aspect, zoom, film offset and the active tile.
     */
    [[nodiscard]] std::array<float, 4> Bounds(float aspect) const noexcept override;

private:

    /**
     * @brief Vertical field of view in degrees.
     */
    float fov_;

    /**
     * @brief Fixed optical aspect when supplied by the model or the application.
     */
    std::optional<float> aspect_;

    /**
     * @brief Film size along the larger image axis.
     */
    float film_gauge_{35};

    /**
     * @brief Horizontal shift relative to the center of the film.
     */
    float film_offset_{};
};

}  // namespace XOS::Nerion
#endif
