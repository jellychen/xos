/**
 * @file rect-area.h
 * @brief One-sided rectangular emitter for physically based materials.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_RECT_AREA_H
#define NXR_RENDER_SCENE_LIGHT_RECT_AREA_H

#include "../../core/color.h"
#include "../object-3d.h"
#include "light-shadow.h"

namespace XOS::Nerion {

/**
 * @brief Emits uniform luminance across a rectangle facing local negative Z.
 * @details Set the position and call LookAt before adding it to a scene. Width and height
 * are authored in world units. The node and its ancestors supply placement and orientation.
 * Set cast_shadow_ to request a perspective shadow tile for receivers in front of the lamp.
 */
class RectAreaLight final : public Object3D {
public:

    /**
     * @brief Construct a rectangular emitter.
     * @param tint Linear RGB color of the emitted light.
     * @param intensity Surface luminance in candela per square meter.
     * @param width Full extent along the rectangle's local X axis.
     * @param height Full extent along the rectangle's local Y axis.
     */
    explicit RectAreaLight(
        Color tint      = {1, 1, 1, 1},
        float intensity = 1,
        float width     = 10,
        float height    = 10) noexcept;

    /**
     * @brief Rotate the emitting face toward a point in the light's parent coordinates.
     * @param x Target X coordinate.
     * @param y Target Y coordinate.
     * @param z Target Z coordinate.
     * @details If an explicit matrix is present, it continues to control the transform.
     * A coincident or nonfinite target leaves the current orientation intact.
     */
    void LookAt(float x, float y, float z) noexcept;

    /**
     * @brief Aim the local negative Z axis at a GLM point.
     * @param target Position relative to the light's parent.
     */
    void LookAt(glm::vec3 target) noexcept {
        LookAt(target.x, target.y, target.z);
    }

    /**
     * @brief Return the power integrated over the emitting area and hemisphere.
     * @return Luminous flux in lumens.
     */
    [[nodiscard]] float Power() const noexcept;

    /**
     * @brief Adjust the intensity to emit the requested luminous flux.
     * @param lumens Finite, nonnegative power in lumens.
     * @throws std::invalid_argument If the power or the emitting area is invalid.
     */
    void SetPower(float lumens);

    /**
     * @brief Linear RGB light tint.
     */
    Color color_;

    /**
     * @brief Luminance of the front face. Zero disables the light.
     */
    float intensity_;

    /**
     * @brief Full width of the emitting face in world units.
     */
    float width_;

    /**
     * @brief Full height of the emitting face in world units.
     */
    float height_;

    /**
     * @brief Configure contact bias, clip distances and the maximum penumbra in texels.
     * @details A single 120 degree projection covers the central emission cone.
     * Outside the projection the rectangular integral remains unshadowed.
     */
    LightShadow shadow_{.normal_bias_ = 0.003f, .radius_ = 24.0f};
};

}  // namespace XOS::Nerion
#endif
