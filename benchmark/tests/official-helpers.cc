/**
 * @file official-helpers.cc
 * @brief Compare webgl_helpers with its actual GLB, edge extraction and moving camera.
 */

#include "official-helpers.h"
#include "official-frame-sequence.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/helpers.h"
#include "../../components/nerion/scene/primitive/edges.h"
#include "../../components/nerion/scene/primitive/wireframe.h"
#include "../../components/nerion/scene/scene.h"

#include <cmath>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Retrieve the mesh without assuming how the GLB loader wraps named node transforms.
 * @param node Current subtree.
 * @return Retained mesh or null for a subtree with no primitives.
 */
std::shared_ptr<Mesh> FindMesh(const std::shared_ptr<Object3D>& node) {
    if (auto mesh = std::dynamic_pointer_cast<Mesh>(node)) {
        return mesh;
    }
    for (const auto& child : node->Children()) {
        if (auto mesh = FindMesh(child)) {
            return mesh;
        }
    }
    return {};
}

/**
 * @brief Build the original hierarchy and expose a deterministic 60 Hz clock.
 * @param path Original LeePerrySmith model.
 * @param run Consumer of the view and animation callback.
 * @return Consumer's capture or timing result.
 */
auto WithHelpers(const std::filesystem::path& path, const auto& run) {
    auto scene = std::make_shared<Scene>();
    scene->SetMsaaSamples(1);
    auto light = scene->CreateChild<PointLight>();
    light->position_.Set(200, 100, 150);
    auto            marker = scene->CreateChild<PointLightHelper>(light, 15);
    constexpr Color kBlue{0, 0, 1};
    constexpr Color kGray{0.2158605f, 0.2158605f, 0.2158605f};
    scene->CreateChild<GridHelper>(400, 40, kBlue, kGray)->position_.Set(-150, -150, 0);
    scene->CreateChild<PolarGridHelper>(200, 16, 8, 64, kBlue, kGray)->position_.Set(200, -150, 0);
    const auto model = ModelLoader{}.Load(path);
    const auto mesh  = model.scene_ ? FindMesh(model.scene_) : nullptr;
    if (!mesh) {
        throw std::runtime_error("Expected a mesh in LeePerrySmith.glb");
    }
    const auto geometry = mesh->GetGeometry();
    geometry->ComputeTangents();
    auto group = scene->CreateChild<Group>();
    group->scale_.Set(50, 50, 50);
    group->Add(model.scene_);
    auto normals  = scene->CreateChild<VertexNormalsHelper>(mesh, 5);
    auto tangents = scene->CreateChild<VertexTangentsHelper>(mesh, 5);
    scene->CreateChild<BoxHelper>(mesh);
    /*
     * The two flanking copies are independent transparent line objects.
     * Measure each after appending it so bounds include the group's scale.
     */
    const auto add = [&](const std::shared_ptr<const Geometry>& edges, float offset) {
        LineBasicMaterial material;
        material.depth_test_  = false;
        material.opacity_     = 0.25f;
        material.transparent_ = true;
        auto line             = group->CreateChild<Line>(edges, material);
        line->position_.x_    = offset;
        scene->CreateChild<BoxHelper>(line);
    };
    add(std::make_shared<WireframeGeometry>(*geometry), 4);
    add(std::make_shared<EdgesGeometry>(*geometry), -4);
    scene->CreateChild<BoxHelper>(group);
    scene->CreateChild<BoxHelper>(scene);

    PerspectiveCamera camera{70, 1, 1000};
    SceneView         view{*scene, camera};
    return run(view, [&](unsigned frame) {
        const double time = -0.0003 * (frame * 1000.0 / 60);
        camera.position_.Set(float(400 * std::cos(time)), 0, float(400 * std::sin(time)));
        camera.LookAt(0, 0, 0);
        light->position_.Set(
            float(300 * std::sin(time * 1.7)),
            float(400 * std::cos(time * 1.5)),
            float(300 * std::cos(time * 1.3)));
        marker->Update();
        normals->Update();
        tangents->Update();
    });
}

}  // namespace

/**
 * @brief Execute the reference frame selection at native resolution.
 * @param renderer Capture device.
 * @param path Original model.
 * @return Stacked captures.
 */
Image CaptureOfficialHelpers(Isolated& renderer, const std::filesystem::path& path) {
    return WithHelpers(path, [&](const SceneView& view, const auto& pose) {
        return CaptureOfficialFrames(
            renderer, view, pose, kOfficialCaptureFrames, OutputTransform::DisplaySrgb(), true);
    });
}

/**
 * @brief Execute the same pose callback through GPU completion.
 * @param options Device settings.
 * @param path Stock GLB file.
 */
void BenchmarkOfficialHelpers(const IsolatedOptions& options, const std::filesystem::path& path) {
    WithHelpers(path, [&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, OutputTransform::DisplaySrgb(), {}, true);
    });
}

}  // namespace XOS::Nerion::test
