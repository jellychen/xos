/**
 * @file environment-state.h
 * @brief Track which panorama produced a temporal lighting sample.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_ENVIRONMENT_STATE_H
#define NXR_RENDER_POSTPROCESS_PASS_ENVIRONMENT_STATE_H

#include "../../scene/ibl/panorama-rotation.h"

#include <array>
#include <memory>

namespace XOS::Nerion {

class Environment;
class Scene;

namespace Detail {

/**
 * @brief Compare illumination inputs before blending radiance from an older frame.
 * @details The view can reuse its attachments after a change, but must discard the
 *          old samples even when the camera, normals and depth match perfectly.
 */
struct EnvironmentState {
    /**
     * @brief Capture the effective lighting and, for final color, the visible sky.
     * @param scene Source of the authored maps and orientations.
     * @param includeSky Include sky-only edits when accumulating the complete image.
     * @return A snapshot that does not extend the lifetime of either GPU resource.
     */
    [[nodiscard]] static EnvironmentState Capture(const Scene& scene, bool includeSky) noexcept;

    /**
     * @brief Compare owners as well as parameters to distinguish recycled object addresses.
     * @param other Inputs stored with the last completed frame.
     * @return True when both frames refer to the same lighting configuration.
     */
    [[nodiscard]] bool operator==(const EnvironmentState& other) const noexcept;

    /**
     * @brief Weak identities of the lighting atlas and optional background atlas.
     */
    std::weak_ptr<const Environment> light_;
    std::weak_ptr<const Environment> sky_;

    /**
     * @brief Record each order with its angles so changing only the order invalidates history.
     */
    PanoramaRotation illumination_{};
    PanoramaRotation background_{};

    /**
     * @brief Light intensity, visible sky intensity and sky roughness, in that order.
     */
    std::array<float, 3> radiance_{};

    /**
     * @brief Local reflection box minimum, maximum and capture position.
     */
    std::array<float, 9> box_{};

    /**
     * @brief Whether the atlas may lose radiance to environment shadow maps.
     */
    bool shadows_{};
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
