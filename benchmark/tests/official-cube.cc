/**
 * @file official-cube.cc
 * @brief Match the cube, authored GIF, camera and animation of webgl_geometry_cube.
 */

#include "official-cube.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <memory>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Install the original example's textured geometry and camera position.
 * @param scene Scene that will own the rotating mesh.
 * @param camera Perspective camera already configured with the example's projection.
 * @param texture Path to the example's source GIF.
 * @return Borrowed mesh whose lifetime is controlled by scene.
 */
Mesh& ConfigureOfficialCube(
    Scene&                       scene,
    PerspectiveCamera&           camera,
    const std::filesystem::path& texture) {
    const TextureSampling sampling{.mipmap_ = TextureSampling::Mipmap::LINEAR};
    // TextureLoader generates trilinear mips, and the stock opaque material only reads GIF RGB.
    MeshBasicMaterial material{
        {1, 1, 1, 1},
        Texture::Load(texture, TextureColorSpace::SRGB, sampling)
    };
    material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
    const auto cube             = std::make_shared<Mesh>(Geometry::Box(), material);
    camera.position_.z_         = 2;
    // Match the browser's resolved 4× default framebuffer.
    scene.SetMsaaSamples(4);
    scene.Add(cube);
    return *cube;
}

/**
 * @brief Set the rotation that follows the specified number of stock animation ticks.
 * @param cube Animated mesh in the native example.
 * @param frame One-based animation frame number.
 */
void SetOfficialCubePose(Mesh& cube, unsigned frame) {
    cube.rotation_.Set(static_cast<float>(frame * 0.005), static_cast<float>(frame * 0.01), 0);
}

}  // namespace

/**
 * @brief Render the r187 stock textured cube at reproducible points in its rotation.
 * @param renderer Native device used to render the image.
 * @param texture Source GIF used as the cube's sRGB color map.
 * @return Vertically stacked poses captured from the same view.
 */
Image CaptureOfficialCube(Isolated& renderer, const std::filesystem::path& texture) {
    PerspectiveCamera camera{70, 0.1f, 100};
    Scene             scene;
    auto&             cube = ConfigureOfficialCube(scene, camera, texture);
    const SceneView   view{scene, camera};
    return CaptureOfficialFrames(
        renderer, view, [&](unsigned frame) { SetOfficialCubePose(cube, frame); });
}

/**
 * @brief Wait for each complete native frame without copying the final attachment to the CPU.
 * @param options Backend used for the measurement.
 * @param texture Path to the matching GIF.
 */
void BenchmarkOfficialCube(const IsolatedOptions& options, const std::filesystem::path& texture) {
    PerspectiveCamera camera{70, 0.1f, 100};
    Scene             scene;
    auto&             cube = ConfigureOfficialCube(scene, camera, texture);
    const SceneView   view{scene, camera};
    BenchmarkOfficialFrames(
        options, view, [&](unsigned frame) { SetOfficialCubePose(cube, frame); });
}

}  // namespace XOS::Nerion::test
