/**
 * @file lit-scenes.h
 * @brief Lit offscreen smoke tests and the scene shared by the Three.js comparison runner.
 */

#ifndef NXR_TESTS_LIT_SCENES_H
#define NXR_TESTS_LIT_SCENES_H

#include "nerion/core/image.h"

namespace XOS::Nerion {
class Isolated;
}

/**
 * @brief Check direct light, opacity, cutout and unlit emitter behavior on the selected device.
 */
void TestLitMaterials(XOS::Nerion::Isolated& renderer);

/**
 * @brief Verify surface opacity maps match base-alpha coverage in the shadow atlas.
 * @param renderer Renderer initialized for the backend under test.
 */
void TestLitAlphaShadows(XOS::Nerion::Isolated& renderer);

/**
 * @brief Render matching PBR and Phong materials with controlled scene lights and textures.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeLitScene(XOS::Nerion::Isolated& renderer);

/**
 * @brief Capture baked Matcap color, procedural fallback, surface maps, and masked blending.
 * @param renderer Native renderer used for the fixture.
 * @param orthographic Use the parallel camera for the second reference.
 * @return Linear RGB with matching foreground and background for the stock r187 comparison.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeMatcap(
    XOS::Nerion::Isolated& renderer, bool orthographic);

/**
 * @brief Capture the default Toon bands and a sampled ramp with multiple light types.
 * @param renderer Native device used for the material comparison.
 * @return Linear pixels for the stock Three.js Toon fixture.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeToon(XOS::Nerion::Isolated& renderer);

/**
 * @brief Render the controlled diffuse material scene shared with the Three.js reference.
 * @param renderer Renderer initialized for the backend under test.
 * @return Linear framebuffer pixels with no output tone mapping.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeLambertScene(XOS::Nerion::Isolated& renderer);

/**
 * @brief Render the classic-material cube blends and scene irradiance beside their controls.
 * @param renderer Renderer initialized for the backend under test.
 * @param basic Whether to capture the Basic cube cases on coarser geometry.
 * @return Linear framebuffer pixels for comparison with the stock Three.js fixture.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeClassicEnvironment(
    XOS::Nerion::Isolated& renderer, bool basic = false);

/**
 * @brief Capture matching hemisphere lights and Phong light maps in linear color.
 * @param renderer Renderer initialized for a native backend.
 * @return Six material regions for comparison with unmodified Three.js r187.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeHemisphereLighting(XOS::Nerion::Isolated& renderer);

/**
 * @brief Capture baked and authored diffuse probes acting on six controlled materials.
 * @param renderer Device under test.
 * @return Linear reference frame paired with the original Three.js LightProbeGenerator.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeLightProbe(XOS::Nerion::Isolated& renderer);

/**
 * @brief Render covered geometry with scene fog and per-material fog opt-out.
 * @param renderer Native device under test.
 * @param exponential Select squared exponential fog and an orthographic camera.
 * @return Linear color matching the corresponding stock Three.js fixture.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreeFog(
    XOS::Nerion::Isolated& renderer, bool exponential);

/**
 * @brief Test fog coverage on a transparent stroke and the effect of disabling fog after a paint.
 * @param renderer Back end rendering the retained SceneView.
 */
void TestFogCoverage(XOS::Nerion::Isolated& renderer);

/**
 * @brief Compare point and spotlight attenuation with several distance exponents.
 * @param renderer Native device used for offscreen rasterization.
 * @return Eight independent scenes packed into a comparison sheet.
 */
[[nodiscard]] XOS::Nerion::Image RenderThreePunctualDecay(XOS::Nerion::Isolated& renderer);

#endif
