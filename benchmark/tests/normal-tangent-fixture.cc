/**
 * @file normal-tangent-fixture.cc
 * @brief Compare Khronos authored and derivative tangent frames with Three.js.
 */

#include "normal-tangent-fixture.h"

#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/ibl/environment.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Find the fixture's mesh through the imported transform hierarchy.
 * @param node Current node in the imported subtree.
 * @return Borrowed mesh or null when this subtree contains no drawable primitive.
 */
const Mesh* FindMesh(const Object3D& node) {
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        return mesh;
    }
    for (const auto& child : node.Children()) {
        if (const auto* mesh = FindMesh(*child)) {
            return mesh;
        }
    }
    return nullptr;
}

/**
 * @brief Generate a colored horizon to distinguish traced directions on smooth metallic cells.
 * @return Prefiltered environment from the same linear panorama as the browser.
 */
std::shared_ptr<const Environment> MakeHorizon() {
    constexpr PixelSize                                 kSize{256, 128};
    std::array<float, kSize.width_ * kSize.height_ * 3> panorama{};
    // The panorama has no longitudinal variation. The warm ground and cool sky make both
    // the sign and the angular slope of the reflected normal visible around the horizon.
    for (int y = 0; y < kSize.height_; ++y) {
        const float vertical = std::cos(std::numbers::pi_v<float> * (y + 0.5f) / kSize.height_);
        const float sky      = 0.5f + 0.5f * std::tanh(10 * vertical);
        for (int x = 0; x < kSize.width_; ++x) {
            const auto pixel    = (y * kSize.width_ + x) * 3;
            panorama[pixel]     = 0.12f + 0.43f * sky;
            panorama[pixel + 1] = 0.055f + 0.61f * sky;
            panorama[pixel + 2] = 0.034f + 0.81f * sky;
        }
    }
    return Environment::FromEquirectangular(kSize, panorama);
}

}  // namespace

/**
 * @brief Verify original glTF texture bindings and capture the same lighting rig as the browser.
 * @param renderer Backend used for the linear offscreen target and readback.
 * @param filename Local reference GLB file.
 * @param back True for the back-facing normal-map capture.
 * @param environment True to light the chart with a warm ground and cool sky.
 * @return Top-down linear RGBA8 pixels.
 */
Image CaptureNormalTangent(
    Isolated&                    renderer,
    const std::filesystem::path& filename,
    bool                         back,
    bool                         environment) {
    const bool  authored = filename.stem() == "NormalTangentMirrorTest";
    const auto  asset    = ModelLoader{}.Load(filename);
    const auto* mesh     = FindMesh(*asset.scene_);
    const auto* material = mesh ? mesh->material_.Standard() : nullptr;
    if (!material || !material->normal_map_ || !material->metallic_roughness_map_ ||
        material->normal_map_->ColorSpace() != TextureColorSpace::LINEAR) {
        throw std::runtime_error("The normal-tangent fixture lost its material bindings");
    }

    // The authored test needs both bitangent signs. The derivative test must exercise the
    // runtime frame rather than silently sharing a generated vertex tangent buffer.
    const auto vertices = mesh->GetGeometry()->Vertices();
    const bool positive = std::ranges::any_of(
        vertices, [](const Vertex& vertex) { return vertex.tangent_sign_ > 0.5f; });
    const bool negative = std::ranges::any_of(
        vertices, [](const Vertex& vertex) { return vertex.tangent_sign_ < -0.5f; });
    if (vertices.empty() || positive != authored || negative != authored) {
        throw std::runtime_error("The fixture is missing the expected tangent handedness cases");
    }

    const float sign = back ? -1 : 1;
    Scene       scene;
    scene.Add(asset.scene_);
    if (environment) {
        scene.environment_ = MakeHorizon();
    } else {
        auto key = std::make_shared<DirectionalLight>(Color{1, 0.82f, 0.61f, 1}, 1.5f);
        key->position_.Set(0.65f, 1.2f, 2.2f * sign);
        scene.Add(std::move(key));
        auto fill = std::make_shared<DirectionalLight>(Color{0.55f, 0.77f, 1, 1}, 0.9f);
        fill->position_.Set(-0.9f, -0.5f, 1.8f * sign);
        scene.Add(std::move(fill));
    }
    OrthographicCamera camera{-1.6f, 1.6f, 1.28f, -1.28f, 0.1f, 16};
    camera.position_.Set(0, -0.06f, 4 * sign);
    camera.LookAt(0, -0.06f, 0);

    renderer.SetTransparentBackground(false);
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    return renderer.RenderToImage(SceneView{scene, camera}, {560, 448});
}

}  // namespace XOS::Nerion::test
