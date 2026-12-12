/**
 * @file scene-helpers-fixture.cc
 * @brief Cover helper geometry, observed object lifetimes and retained eye views.
 */

#include "scene-helpers-fixture.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/stereo.h"
#include "../../components/nerion/scene/helpers.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/skin.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Keep fixture assertions active in optimized builds.
 * @param condition Required state.
 * @param message Failure reported by the command line runner.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check failure paths without masking other exception types.
 * @param operation Invalid edit which must fail before publishing partial state.
 */
void Reject(auto operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid guide or view edit unexpectedly succeeded");
}

/**
 * @brief Verify local guide topology and replacement of observed world bounds.
 */
void CheckShapes() {
    AxesHelper axes;
    axes.SetColors({0, 1, 0}, {1, 0, 0}, {0, 0, 1});
    Require(
        axes.GetGeometry()->Vertices().size() == 6 && axes.GetGeometry()->Colors()[1].g_ == 1,
        "Axis tint did not reach both vertices");
    const auto previous = axes.GetGeometry();
    Reject([&] { axes.SetGeometry(Geometry::Box()); });
    Require(previous == axes.GetGeometry(), "Invalid edit lost the line geometry");
    Require(
        GridHelper{}.GetGeometry()->Vertices().size() == 44 &&
            PolarGridHelper{}.GetGeometry()->Vertices().size() == 1056,
        "Grid boundaries or radial segments missing");
    Reject([] { GridHelper invalid{10, 0}; });
    Box3Helper bounds{
        Box3{{-1, -1, -1}, {1, 1, 1}}
    };
    Require(bounds.GetGeometry()->Vertices().size() == 24, "Box should have twelve edges");
    bounds.Update(Box3{});
    Require(bounds.GetGeometry()->Vertices().empty(), "Empty bounds retained stale edges");
    PlaneHelper plane{
        Plane{{0, 1, 0}, -2}
    };
    Require(
        plane.GetGeometry()->Vertices().size() == 12 && plane.Children().size() == 1 &&
            plane.position_.y_ == 2,
        "Plane guide is missing the fill or is off the plane");
    ArrowHelper arrow;
    arrow.SetDirection({0, -1, 0});
    arrow.SetLength(3);
    Require(arrow.Children().size() == 2, "Arrow shaft or tip missing");
    Reject([&] { arrow.SetDirection({}); });

    auto root          = std::make_shared<Object3D>();
    root->position_.x_ = 4;
    auto box           = root->CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{});
    auto outline       = root->CreateChild<BoxHelper>(root);
    /*
     * Measuring a helper's own old bounds would prevent the new bounds shrinking.
     * A transformed parent also exposes accidental double translations.
     */
    box->scale_.Set(0.2f, 0.2f, 0.2f);
    outline->Update();
    const auto vertices = outline->GetGeometry()->Vertices();
    Require(
        vertices.size() == 24 && std::abs(vertices.front().position_.x_ - 0.1f) < 1e-5f,
        "Observed bounds include the old helper or the parent transform twice");
    root.reset();
    outline->Update();
    Require(outline->GetGeometry()->Vertices().empty(), "Helper retained the observed root");
}

/**
 * @brief Check shared UV derivatives, mirrored islands and zero-area UV fallback.
 */
void CheckTangentFrames() {
    std::vector<Vertex> vertices{
        {{0, 0, 0}, {0, 0}, {0, 0, 2}},
        {{1, 0, 0}, {1, 0}, {0, 0, 2}},
        {{0, 1, 0}, {0, 1}, {0, 0, 2}},
        {{1, 1, 0}, {1, 1}, {0, 0, 2}}
    };
    Geometry indexed{
        vertices, std::vector<std::uint32_t>{0, 1, 2, 2, 1, 3}
    };
    indexed.NormalizeNormals();
    indexed.ComputeTangents();
    for (const auto& vertex : indexed.Vertices()) {
        Require(
            vertex.normal_.z_ == 1 && vertex.tangent_.x_ == 1 && vertex.tangent_sign_ == 1,
            "Shared UV derivative was not normalized");
    }
    /*
     * Reverse the U axis in a pending edit. Computation must consume the edited
     * stream and publish the mirrored frame without a separate MarkNeedsUpdate.
     */
    for (auto& vertex : indexed.EditVertices()) {
        vertex.uv_.x_ *= -1;
    }
    indexed.ComputeTangents();
    Require(
        indexed.Vertices()[1].tangent_.x_ == -1 && indexed.Vertices()[1].tangent_sign_ == -1,
        "Mirrored UVs lost their handedness");
    vertices.pop_back();
    Geometry triangle{vertices};
    triangle.ComputeTangents();
    Require(triangle.Vertices()[0].tangent_.x_ == 1, "Unindexed triangle lost its tangent");
    triangle.EditVertices()[1].uv_ = {};
    triangle.ComputeTangents();
    Require(
        triangle.Vertices()[0].tangent_sign_ == 0 && triangle.Vertices()[0].tangent_.x_ == 0,
        "Collapsed UVs retained a stale tangent");
    Reject([] { AxesHelper{}.GetGeometry()->ComputeTangents(); });
}

/**
 * @brief Ensure joint links are unique across primitives and directions follow the mesh.
 */
void CheckMeshGuides() {
    auto root           = std::make_shared<Object3D>();
    auto parent         = root->CreateChild<Object3D>();
    auto child          = parent->CreateChild<Object3D>();
    auto skin           = std::make_shared<Skin>();
    skin->joints_       = {parent, child};
    auto       geometry = Geometry::Box();
    const auto count    = geometry->Vertices().size();
    for (auto& vertex : geometry->EditVertices()) {
        vertex.normal_       = {1, 1, 0};
        vertex.tangent_      = {1, -1, 0};
        vertex.tangent_sign_ = 1;
    }
    geometry->MarkNeedsUpdate();
    auto first   = root->CreateChild<Mesh>(geometry, MeshBasicMaterial{});
    first->skin_ = skin;
    root->CreateChild<Mesh>(geometry, MeshBasicMaterial{})->skin_ = skin;
    SkeletonHelper skeleton{root};
    child->position_.y_ = 2;
    skeleton.Update();
    const auto bones = skeleton.GetGeometry()->Vertices();
    Require(
        bones.size() == 2 && bones[0].position_.y_ == 2 && bones[1].position_.y_ == 0,
        "Animated skeleton is duplicated or stale");
    first->scale_.x_ = 2;
    VertexNormalsHelper  normals{first};
    VertexTangentsHelper tangents{first};
    const auto           n = normals.GetGeometry()->Vertices();
    const auto           t = tangents.GetGeometry()->Vertices();
    Require(
        count && n.size() == 2 * count && t.size() == n.size() &&
            std::abs(n[1].position_.x_ - n[0].position_.x_ - 1 / std::sqrt(5.0f)) < 1e-5f &&
            std::abs(t[1].position_.x_ - t[0].position_.x_ - 2 / std::sqrt(5.0f)) < 1e-5f,
        "Nonuniform scale confused tangent and normal transforms");
}

/**
 * @brief Check authored light shapes, projection variants and source removal.
 */
void CheckOptics() {
    auto            light = std::make_shared<SpotLight>();
    SpotLightHelper cone{light};
    Require(cone.GetGeometry()->Vertices().size() == 74, "Incomplete spot guide");
    light.reset();
    cone.Update();
    Require(cone.GetGeometry()->Vertices().empty(), "Expired light is still displayed");
    Require(
        DirectionalLightHelper{std::make_shared<DirectionalLight>()}
                    .GetGeometry()
                    ->Vertices()
                    .size() == 10 &&
            HemisphereLightHelper{std::make_shared<HemisphereLight>()}
                    .GetGeometry()
                    ->Vertices()
                    .size() == 24 &&
            !PointLightHelper{std::make_shared<PointLight>()}.GetGeometry()->Vertices().empty(),
        "Missing light guide edges");
    auto area = std::make_shared<RectAreaLight>(Color{1, 0.5f, 0.25f}, 4, 4, 2);
    area->scale_.Set(2, 3, 4);
    RectAreaLightHelper panel{area};
    Require(
        panel.GetGeometry()->Vertices().size() == 5 && panel.Children().size() == 1 &&
            panel.material_.color_.g_ == 0.5f && panel.matrix_ && (*panel.matrix_)[0] == 2 &&
            (*panel.matrix_)[5] == 1,
        "Area guide lost its physical size, face or hue");
    area.reset();
    panel.Update();
    Require(
        !panel.Children()[0]->visible_ && panel.GetGeometry()->Vertices().empty(),
        "Released area light left its panel visible");
    auto         camera = std::make_shared<PerspectiveCamera>();
    CameraHelper guide{camera};
    camera->SetViewOffset(800, 600, 400, 0, 400, 600);
    camera->SetFilmOffset(2);
    guide.Update();
    const auto corners = guide.GetGeometry()->Vertices();
    Require(
        corners.size() == 50 && corners[0].position_.x_ > 0 &&
            corners[2].position_.x_ > corners[0].position_.x_,
        "Perspective guide ignored lens shift");
    CameraHelper ortho{std::make_shared<OrthographicCamera>()};
    const auto   parallel = ortho.GetGeometry()->Vertices();
    Require(
        parallel.size() == 50 && parallel[0].position_.x_ == parallel[2].position_.x_,
        "Orthographic view widens with depth");
}

/**
 * @brief Test stable handles, off-axis convergence and eye-specific layers with an odd width.
 * @param renderer Backend executing both retained views.
 */
void CheckStereo(Isolated& renderer) {
    constexpr PixelSize size{321, 160};
    auto                scene = std::make_shared<Scene>();
    scene->background_        = Color{0, 0, 0, 1};
    scene
        ->CreateChild<Mesh>(
            Geometry::Box(),
            MeshBasicMaterial{
                .color_ = {1, 0, 0}
    })
        ->layers_.Set(1);
    scene
        ->CreateChild<Mesh>(
            Geometry::Box(),
            MeshBasicMaterial{
                .color_ = {0, 1, 0}
    })
        ->layers_.Set(2);
    StereoCamera stereo;
    stereo.aspect_   = 0.5f;
    const auto views = stereo.CreateView(scene, size);
    Reject([&] { views->AddCamera(stereo.Left(), {0, 0, 0, 1}); });
    Reject([&] { views->AddCamera(nullptr, {0, 0, 1, 1}); });
    const auto left  = stereo.Left();
    left->user_data_ = 7;
    PerspectiveCamera source;
    source.focus_ = source.position_.z_;
    stereo.Update(source, float(size.width_) / size.height_);
    Require(
        left == stereo.Left() && std::any_cast<int>(left->user_data_) == 7 &&
            std::abs(stereo.Right()->position_.x_ - left->position_.x_ - stereo.eye_sep_) < 1e-6f,
        "Stereo update lost a camera or its eye separation");
    for (const auto& eye : {left, stereo.Right()}) {
        const auto bounds = eye->ViewBounds(source.focus_);
        Require(
            std::abs(eye->position_.x_ + (bounds[0] + bounds[1]) * 0.5f) < 1e-6f,
            "Focus plane has horizontal disparity");
    }
    source.position_.Set(0, 0, 0);
    Reject([&] { stereo.Update(source); });
    const auto image = renderer.RenderToImage(*views, size);
    const auto l     = (80 * size.width_ + 80) * 4;
    const auto r     = (80 * size.width_ + 240) * 4;
    Require(
        image.pixels_[l] > 240 && image.pixels_[l + 1] == 0 && image.pixels_[r] == 0 &&
            image.pixels_[r + 1] > 240 && image.pixels_.back() == 255,
        "Stereo eye isolation or odd-width coverage failed");
}

}  // namespace

/**
 * @brief Draw a guide scene with ordinary mesh and line materials on this device.
 * @param renderer Isolated renderer with no other fixture state required.
 * @return Full guide scene, ready for cross-backend comparison.
 */
Image CaptureSceneHelpers(Isolated& renderer) {
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    CheckShapes();
    CheckTangentFrames();
    CheckMeshGuides();
    CheckOptics();
    CheckStereo(renderer);
    Scene scene;
    scene.background_                                   = Color{0.02f, 0.04f, 0.08f, 1};
    scene.CreateChild<GridHelper>(12, 24)->position_.y_ = -0.5f;
    scene.CreateChild<PolarGridHelper>(1.5f, 12, 4, 64)->position_.y_ = -0.48f;
    auto box                                                          = scene.CreateChild<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
                                                                     .color_ = {0.1f, 0.35f, 0.65f}
    });
    box->rotation_.y_ = 0.4f;
    scene.CreateChild<BoxHelper>(box);
    scene.CreateChild<AxesHelper>(2);
    scene.CreateChild<ArrowHelper>(Vec3{-1, 1, 0}, Vec3{-1, 0, 0}, 1.5f, Color{1, 0.5f, 0});
    PerspectiveCamera camera{40};
    camera.position_.Set(4, 3, 6);
    camera.LookAt(0, 0.25f, 0);
    auto       image  = renderer.RenderToImage(scene, camera, {640, 432});
    const auto center = 4 * (216 * 640 + 320);
    Require(image.pixels_[center + 2] > 120, "Helper scene did not draw its subject");
    return image;
}

}  // namespace XOS::Nerion::test
