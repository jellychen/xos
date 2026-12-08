/**
 * @file official-rect-area.cc
 * @brief Match the rotating rectangular lights, floor and torus knot of webgl_lights_rectarealight.
 */

#include "official-rect-area.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/rect-area.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Create the authored floor's two-by-two linear roughness texture and its UV repeat.
 * @return Shared texture sampled as in the original CanvasTexture.
 */
std::shared_ptr<const Texture> MakeFloorRoughness() {
    Image checker{
        {2, 2},
        {
         255, 255,
         255, 255,
         0, 0,
         0, 255,
         0, 0,
         0, 255,
         255, 255,
         255, 255,
         }
    };
    const TextureSampling sampling{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .mipmap_        = TextureSampling::Mipmap::LINEAR,
        .wrap_u_        = TextureSampling::Wrap::REPEAT,
        .wrap_v_        = TextureSampling::Wrap::REPEAT,
    };
    const auto texture =
        std::make_shared<const Texture>(std::move(checker), TextureColorSpace::LINEAR, sampling);
    return Texture::WithCoordinates(
        texture,
        {
            .scale_ = {400, 400}
    });
}

/**
 * @brief Install the three original lights, their visible helpers and the lit meshes.
 * @param scene Scene that will retain every drawable and light.
 * @param camera Perspective camera already configured with the example's projection.
 * @return Lights borrowed from scene in red, green and blue order.
 */
std::array<RectAreaLight*, 3> ConfigureOfficialRectArea(Scene& scene, PerspectiveCamera& camera) {
    // Match the authoring sample's opaque canvas, camera pose and multisampling.
    scene.SetMsaaSamples(4);
    camera.position_.Set(0, 5, -15);
    camera.LookAt(0, 5.5f, 0);

    // All three helpers use the same closed outline and back-facing fill mesh.
    const auto outline = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_STRIP,
        std::vector<Vertex>{
            {{2, 5, 0}},
            {{-2, 5, 0}},
            {{-2, -5, 0}},
            {{2, -5, 0}},
            {{2, 5, 0}},
        });
    const auto                     fill = Geometry::Plane(4, 10);
    constexpr std::array<Color, 3> kTints{
        {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}}
    };
    constexpr std::array          kHorizontalPositions{-5.0f, 0.0f, 5.0f};
    std::array<RectAreaLight*, 3> lights{};
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const auto light = std::make_shared<RectAreaLight>(kTints[i], 5, 4, 10);
        light->position_.Set(kHorizontalPositions[i], 6, 5);
        MeshBasicMaterial helper{kTints[i]};
        helper.fog_ = false;
        light->Add(std::make_shared<Line>(outline, helper));
        helper.side_ = MaterialSide::BACK;
        light->Add(std::make_shared<Mesh>(fill, helper));
        lights[i] = light.get();
        scene.Add(light);
    }

    // Decode the stock floor color 0x444444 from sRGB. The green channel of the
    // packed texture varies roughness while the dielectric floor keeps metalness at zero.
    constexpr float      kFloorChannel = 0.05780543f;
    MeshStandardMaterial floor;
    floor.color_                  = {kFloorChannel, kFloorChannel, kFloorChannel, 1};
    floor.metallic_roughness_map_ = MakeFloorRoughness();
    scene.Add(std::make_shared<Mesh>(Geometry::Box(2000, 0.1f, 2000), floor));

    MeshStandardMaterial material;
    material.roughness_ = 0;
    const auto knot    = std::make_shared<Mesh>(Geometry::TorusKnot(1.5f, 0.5f, 200, 16), material);
    knot->position_.y_ = 5.5f;
    scene.Add(knot);
    return lights;
}

/**
 * @brief Update the three light rotations using the stock rates at 60 updates per second.
 * @param lights Lights in red, green and blue order.
 * @param frame One-based animation frame number.
 */
void SetRectAreaPose(const std::array<RectAreaLight*, 3>& lights, unsigned frame) {
    const auto time         = static_cast<float>(frame / 60.0);
    lights[0]->rotation_.y_ = -time;
    lights[1]->rotation_.y_ = 0.5f * time;
    lights[2]->rotation_.y_ = time;
}

}  // namespace

/**
 * @brief Capture the scene using the shared official-example pose sequence.
 * @param renderer Graphics device used for the rendering and capture.
 * @return Top-down image of the three captured poses.
 */
Image CaptureOfficialRectArea(Isolated& renderer) {
    PerspectiveCamera camera{45, 1, 1000};
    Scene             scene;
    const auto        lights = ConfigureOfficialRectArea(scene, camera);
    const SceneView   view{scene, camera};
    return CaptureOfficialFrames(
        renderer, view, [&](unsigned frame) { SetRectAreaPose(lights, frame); });
}

/**
 * @brief Measure each scene update through GPU completion, without pixel transfer.
 * @param options Native backend configuration for the benchmark.
 */
void BenchmarkOfficialRectArea(const IsolatedOptions& options) {
    PerspectiveCamera camera{45, 1, 1000};
    Scene             scene;
    const auto        lights = ConfigureOfficialRectArea(scene, camera);
    const SceneView   view{scene, camera};
    BenchmarkOfficialFrames(options, view, [&](unsigned frame) { SetRectAreaPose(lights, frame); });
}

}  // namespace XOS::Nerion::test
