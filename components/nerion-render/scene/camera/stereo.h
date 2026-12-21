/**
 * @file stereo.h
 * @brief Off-axis stereo projections with a shared focus distance.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_STEREO_H
#define NXR_RENDER_SCENE_CAMERA_STEREO_H

#include "array.h"
#include "perspective.h"
#include "../../core/pixel-size.h"

namespace XOS::Nerion {

/**
 * @brief Call Update after moving the main camera, then render either eye or both.
 * @details Both eye objects remain stable so a previously created SceneView can
 * continue to reference its camera through projection and pose changes.
 */
class StereoCamera final {
public:

    /**
     * @brief Create left and right projections with extra visibility layers 1 and 2.
     */
    StereoCamera();

    /**
     * @brief Update parallel eye poses and opposing horizontal frustum shifts.
     * @param camera Source pose, FOV, zoom, clipping planes and focus distance.
     * @param viewAspect Full image width divided by height if the camera has no fixed aspect.
     * @throws std::invalid_argument For invalid optics, aspect, separation or pose.
     */
    void Update(const PerspectiveCamera& camera, float viewAspect = 1);

    /**
     * @brief Return the left camera, including its independent layer mask.
     */
    [[nodiscard]] const std::shared_ptr<PerspectiveCamera>& Left() const noexcept {
        return left_;
    }

    /**
     * @brief Return the right camera, including its independent layer mask.
     */
    [[nodiscard]] const std::shared_ptr<PerspectiveCamera>& Right() const noexcept {
        return right_;
    }

    /**
     * @brief Create two equal viewports for a side-by-side stereo display.
     * @param scene Content shared by both eyes.
     * @param size Full logical output size. An odd trailing pixel belongs to the right view.
     * @return A retained group that can outlive the stereo rig.
     */
    [[nodiscard]] std::shared_ptr<ArrayCamera> CreateView(
        const std::shared_ptr<const Scene>& scene,
        PixelSize                           size) const;

    /**
     * @brief Physical eye separation in scene units. Zero gives coincident projections.
     */
    float eye_sep_{0.064f};

    /**
     * @brief Eye aspect multiplier. Use 0.5 for side-by-side output and 1 for full frames.
     */
    float aspect_{1};

private:

    /**
     * @brief Stable camera owners retained by views independently of the rig.
     */
    std::shared_ptr<PerspectiveCamera> left_;
    std::shared_ptr<PerspectiveCamera> right_;
};

}  // namespace XOS::Nerion
#endif
