/**
 * @file scene-lighting.h
 * @brief World-space illumination shared by all lit draws in a scene view.
 */

#ifndef NXR_ADAPTER_SCENE_LIGHTING_H
#define NXR_ADAPTER_SCENE_LIGHTING_H

#include "../core/matrix.h"
#include "scene-raster-uniforms.h"

#include <glm/vec4.hpp>

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed float4 lighting data matching std140 and Metal constant-buffer alignment.
 */
struct alignas(16) SceneLighting {
    /**
     * @brief Combined capacity for punctual and rectangular lights in one View.
     */
    static constexpr int capacity_ = 64;

    /**
     * @brief Shared clipping and fog prefix used by unlit and lit fragments.
     */
    SceneRasterUniforms raster_{};

    /**
     * @brief Camera's world XYZ and the punctual light count in W.
     */
    glm::vec4 camera_{};

    /**
     * @brief Uniform irradiance in RGB. W gives the highest active polynomial degree, 0 to 2.
     */
    glm::vec4 ambient_{};

    /**
     * @brief Environment intensity, cosine and sine of its rotation, and rectangle count.
     */
    glm::vec4 environment_{};

    /**
     * @brief Toward-light direction with W=-1, point position with range, or rectangle position.
     * @details Punctual sources grow from the beginning. Rectangles grow from the end and
     * store half-width X in W.
     */
    std::array<glm::vec4, capacity_> lights_{};

    /**
     * @brief Linear RGB light intensity. Rectangles store half-width Y in W.
     */
    std::array<glm::vec4, capacity_> energy_{};

    /**
     * @brief Spotlight outward axis and outer cosine, or rectangle half-height and half-width Z.
     * @details Spotlight inner cosine is kept in the corresponding energy vector's W.
     */
    std::array<glm::vec4, capacity_> cones_{};

    /**
     * @brief Distance decay of each local light, packed four exponents per vector.
     */
    std::array<glm::vec4, capacity_ / 4> light_decay_{};

    /**
     * @brief Transform a world-space exit ray into the destination's zero-to-one clip space.
     */
    Matrix world_to_clip_{};

    /**
     * @brief XY scale and XY offset mapping destination UVs into the copied view rectangle.
     */
    glm::vec4 backdrop_uv_{};

    /**
     * @brief Constant world-space view direction for parallel rays, with orthographic mode in W.
     */
    glm::vec4 eye_direction_{};

    /**
     * @brief View-space basis for the geometry roughness derived from interpolated normals.
     */
    Matrix world_to_view_{};

    /**
     * @brief Combined linear coefficients for the world normal's X, Y and Z.
     * @details Hemisphere lights and probes contribute to the same diffuse polynomial.
     */
    std::array<glm::vec4, 3> diffuse_gradient_{};

    /**
     * @brief Combined probe coefficients for XY, YZ, Z², XZ and X²−Y².
     */
    std::array<glm::vec4, 5> diffuse_curvature_{};

    /**
     * @brief Wide-line projection scales, followed by perspective shifts or reciprocal depth scale.
     * @details This final vector is consumed by the CPU when packing line shader controls.
     */
    glm::vec4 line_projection_{};
};

static_assert(SceneLighting::capacity_ % 4 == 0);
static_assert(
    sizeof(SceneLighting) ==
    sizeof(SceneRasterUniforms) +
        (22 + 3 * SceneLighting::capacity_ + SceneLighting::capacity_ / 4) * 16);

/**
 * @brief Native shader layout of the preceding View block.
 */
inline constexpr auto litLightingType = R"shader(
struct Lighting {
    NxrSceneRaster raster;
    float4 camera;
    float4 ambient;
    float4 environment;
    float4 lights[NXR_MAX_LIGHTS];
    float4 energy[NXR_MAX_LIGHTS];
    float4 cones[NXR_MAX_LIGHTS];
    float4 lightDecay[NXR_MAX_LIGHTS / 4];
    float4x4 worldToClip;
    float4 backdropUV;
    float4 eyeDirection;
    float4x4 worldToView;
    float4 diffuseGradient[3];
    float4 diffuseCurvature[5];
};
)shader";

}  // namespace XOS::Nerion::Detail
#endif
