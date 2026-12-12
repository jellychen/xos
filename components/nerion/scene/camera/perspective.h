/**
 * @file perspective.h
 * @brief Perspective camera. Use position.Set() and LookAt() to place it, then pass it to a
 * SceneView.
 */

#ifndef NXR_SCENE_CAMERA_PERSPECTIVE_H
#define NXR_SCENE_CAMERA_PERSPECTIVE_H

#include "projection.h"
#include "../../core/vec2.h"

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
     * @brief Set the vertical field of view in degrees before applying optical zoom.
     * @param fov Finite angle strictly between zero and 180 degrees.
     * @throws std::invalid_argument If the angle cannot define a perspective frustum.
     */
    void SetFov(float fov);

    /**
     * @brief Set vertical FOV using focal length and the film height at the resolved aspect.
     * @param focalLength Finite positive focal length in the same units as the film gauge.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @throws std::invalid_argument If the lens settings cannot define a finite FOV.
     */
    void SetFocalLength(float focalLength, float viewAspect = 1.0f);

    /**
     * @brief Convert the unzoomed FOV to a focal length in the units of the film gauge.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @return Focal length before optical zoom, film shift or projection crop.
     * @throws std::invalid_argument If the resolved aspect is nonfinite or nonpositive.
     */
    [[nodiscard]] float FocalLength(float viewAspect = 1.0f) const;

    /**
     * @brief Return the vertical field of view in degrees after applying Zoom().
     * @return Full-image angle before any crop or horizontal lens shift.
     */
    [[nodiscard]] float EffectiveFov() const noexcept;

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
     * @brief Read the horizontal film dimension for the resolved camera aspect.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @return Film width in the units of the film gauge.
     * @throws std::invalid_argument If the resolved aspect is nonfinite or nonpositive.
     */
    [[nodiscard]] float FilmWidth(float viewAspect = 1.0f) const;

    /**
     * @brief Read the vertical film dimension for the resolved camera aspect.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @return Film height in the units of the film gauge.
     * @throws std::invalid_argument If the resolved aspect is nonfinite or nonpositive.
     */
    [[nodiscard]] float FilmHeight(float viewAspect = 1.0f) const;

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

    /**
     * @brief Project the active frustum onto a plane perpendicular to its forward axis.
     * @param distance Nonnegative distance in scene units from the camera.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @return Left, right, bottom and top in camera-space units after zoom, shift and crop.
     * @throws std::invalid_argument If the distance or resolved aspect is invalid.
     */
    [[nodiscard]] std::array<float, 4> ViewBounds(float distance, float viewAspect = 1.0f) const;

    /**
     * @brief Measure the visible width and height at a distance along the camera's forward axis.
     * @param distance Nonnegative distance in scene units from the camera.
     * @param viewAspect Width divided by height when the camera follows its View.
     * @return Active frustum width and height, including zoom and crop.
     * @throws std::invalid_argument If the distance or resolved aspect is invalid.
     */
    [[nodiscard]] Vec2 ViewSize(float distance, float viewAspect = 1.0f) const;

    /**
     * @brief Positive distance to the zero-parallax plane for StereoCamera::Update.
     * @details This does not change the projection of a single perspective view.
     */
    float focus_{10};

private:

    /**
     * @brief Validate the aspect shared by the public lens calculations.
     * @param viewAspect Width divided by height when no fixed aspect is set.
     * @return Fixed camera aspect or the supplied View aspect.
     * @throws std::invalid_argument If the resolved aspect is nonfinite or nonpositive.
     */
    [[nodiscard]] float ResolveLensAspect(float viewAspect) const;

    /**
     * @brief Vertical field of view in degrees.
     */
    float fov_{};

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
