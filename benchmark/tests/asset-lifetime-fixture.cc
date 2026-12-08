/**
 * @file asset-lifetime-fixture.cc
 * @brief Exercise successful and failed imports, queued GPU work and View destruction.
 */

#include "asset-lifetime-fixture.h"

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Retain only observations of imported geometry and textures.
 * @param node Root of the imported subtree.
 * @param geometries Observed CPU geometry handles.
 * @param textures Observed base textures that will be bound by the scene pass.
 */
void ObserveMeshResources(
    Object3D&                                   node,
    std::vector<std::weak_ptr<const Geometry>>& geometries,
    std::vector<std::weak_ptr<const Texture>>&  textures) {
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        // Imported geometry outside the fixture's camera must still enter the upload path.
        node.frustum_culled_ = false;
        geometries.emplace_back(mesh->GetGeometry());
        if (mesh->material_.map_) {
            textures.emplace_back(mesh->material_.map_);
        }
    }
    for (const auto& child : node.Children()) {
        ObserveMeshResources(*child, geometries, textures);
    }
}

/**
 * @brief Require failure before the invalid import can join the application scene.
 * @param loader Loader used by the following valid iterations.
 * @param invalid Input that fails while decoding mesh data.
 */
void RejectMalformedAsset(const ModelLoader& loader, const std::filesystem::path& invalid) {
    try {
        static_cast<void>(loader.Load(invalid));
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Malformed meshopt data was accepted during the lifetime test");
}

}  // namespace

/**
 * @brief Remove each transient View immediately after dispatch and drain only between bursts.
 * @param renderer Graphics implementation whose queue may still own the removed View's resources.
 * @param fixtures Valid and corrupted model sources shared with other renderer tests.
 */
void TestAssetLifetimes(Isolated& renderer, const std::filesystem::path& fixtures) {
    constexpr PixelSize                       kSize{96, 64};
    constexpr unsigned                        kBursts = 12;
    constexpr std::array<std::string_view, 4> kAssets{
        "gltf-webp.gltf", "gltf-material-variants.glb", "fbx-concave.fbx", "obj-materials.obj"};
    const ModelLoader                          loader;
    const auto                                 malformed = fixtures / "meshopt-invalid-sparse.glb";
    std::vector<std::weak_ptr<const Geometry>> geometries;
    std::vector<std::weak_ptr<const Texture>>  textures;
    std::vector<std::weak_ptr<const Group>>    roots;
    OrthographicCamera                         camera{-3, 3, 2, -2, 0.1f, 100};
    camera.position_.z_ = 8;

    // The stable lower View probes stale color and state after the upper View is destroyed.
    Scene stableScene;
    stableScene.Add(std::make_shared<Mesh>(
        Geometry::Plane(6.1f, 4.1f),
        MeshBasicMaterial{
            {0.24f, 0.51f, 0.79f, 1}
    }));
    const auto& stableView = renderer.CreateView<SceneView>(stableScene, camera);
    renderer.UpdateView(stableView, kSize);
    const auto intact = renderer.ComposeToImage(kSize);

    for (unsigned burst = 0; burst < kBursts; ++burst) {
        RejectMalformedAsset(loader, malformed);
        for (const auto name : kAssets) {
            Scene scene;
            scene.SetMsaaSamples(burst % 2 ? 4 : 1);
            const auto asset = loader.Load(fixtures / name);
            scene.Add(asset.scene_);
            roots.emplace_back(asset.scene_);
            ObserveMeshResources(*asset.scene_, geometries, textures);
            auto& view = renderer.CreateView<SceneView>(scene, camera);
            // Vary physical allocation sizes without forcing a readback between submissions.
            const PixelSize extent{kSize.width_ + static_cast<int>(burst % 3) * 8, kSize.height_};
            renderer.UpdateView(view, extent);
            if (!renderer.Root().Remove(view)) {
                throw std::runtime_error("Could not remove the transient model View");
            }
        }
        if (renderer.ComposeToImage(kSize).pixels_ != intact.pixels_) {
            throw std::runtime_error("A released View changed the retained lower layer");
        }
    }
    renderer.Root().Clear();
    // Finish a new frame after the last image token retires, then check imported ownership.
    static_cast<void>(renderer.RenderToImage(kSize));
    const auto anyAlive = [](const auto& handles) {
        return std::ranges::any_of(handles, [](const auto& owner) { return !owner.expired(); });
    };
    if (geometries.size() < kBursts * kAssets.size() || textures.empty() || anyAlive(roots) ||
        anyAlive(geometries) || anyAlive(textures)) {
        throw std::runtime_error("Imported scene, geometry or texture ownership did not retire");
    }
    std::cout << roots.size() << " model loads, " << kBursts << " rejected imports, "
              << geometries.size() << " geometries and " << textures.size()
              << " texture references retired after queued View releases\n";
}

}  // namespace XOS::Nerion::test
