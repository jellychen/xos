/**
 * @file transformer.cc
 * @brief Verify transform handles, ray hits and screen sizing on an explicit raster device.
 * @details Run nerion_transformer_tests BACKEND [OUTPUT_DIRECTORY] [ANGLE_DIRECTORY].
 */

#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/axis.h"
#include "../../components/nerion/renderable/bound-box.h"
#include "../../components/nerion/renderable/coordinate.h"
#include "../../components/nerion/renderable/cursor.h"
#include "../../components/nerion/renderable/haft.h"
#include "../../components/nerion/renderable/transformer.h"
#include "../../components/nerion/scene/query/raycaster.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/material/standard.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/utils/write-png.h"
#include "../../components/nerion/view/view-group.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <numbers>
#include <vector>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Fail a device check even in release builds.
 * @param condition Expected rendering invariant.
 * @param reason Diagnostic for a failed invariant.
 * @throws std::runtime_error When the device produced an unexpected result.
 */
void Check(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Read a top-down pixel component in a regression capture.
 * @param image Completed RGBA8 frame.
 * @param x Horizontal pixel index.
 * @param y Vertical pixel index.
 * @param channel Component index, defaulting to coverage.
 * @return One byte in the range [0, 255].
 */
int Pixel(const Image& image, int x, int y, int channel = 3) {
    return image.pixels_.at(4 * (image.size_.width_ * y + x) + channel);
}

using Handle = Transformer::Handle;
using Mode   = Transformer::Mode;
using Stage  = Transformer::Stage;

/**
 * @brief Verify multiple turns, signed scale, matrix overrides and mode filtering.
 * @param tool Attached controller.
 * @param node Identity target at the origin.
 * @param camera Front camera at Z = 2.
 * @param size Logical input extent.
 */
void CheckRotationAndScale(Transformer& tool, Object3D& node, Camera& camera, PixelSize size) {
    tool.SetMode(Mode::ROTATE);
    Check(
        tool.Pick(camera, size, {245, 200}) == Handle::ROTATE_Y,
        "Expected edge-on Y arc instead of a translation shaft");
    Check(tool.PointerDown(camera, size, {270, 200}), "Rotation capture failed");
    Check(tool.Active() == Handle::ROTATE_Z, "Wrong rotation axis");

    /*
     * End at 450 degrees, including both principal angle branch crossings.
     */
    for (Vec2 p : std::array<Vec2, 5>{
             {{200, 130}, {130, 200}, {200, 270}, {270, 200}, {200, 130}}
    }) {
        Check(tool.PointerMove(camera, size, p), "Rotation sample rejected");
    }
    Check(
        std::abs(node.rotation_.z_ - std::numbers::pi_v<float> / 2) < 1e-4f,
        "Incorrect local Euler rotation");
    tool.Cancel();
    node.quaternion_ = {0, 0, 0, 1};
    Check(tool.PointerDown(camera, size, {270, 200}), "Quaternion capture failed");
    tool.PointerMove(camera, size, {200, 130});
    Check(std::abs((*node.quaternion_)[2] - std::sqrt(0.5f)) < 1e-5f, "Quaternion lost");
    tool.Cancel();
    node.quaternion_.reset();

    /*
     * Local scale must never replace a signed authored component with an absolute value.
     */
    tool.SetMode(Mode::SCALE);
    node.scale_ = {-2, 3, 4};
    Check(tool.PointerDown(camera, size, {270, 200}), "Knob capture failed");
    tool.PointerMove(camera, size, {305, 200});
    Check(node.scale_.x_ == -3 && node.scale_.y_ == 3 && node.scale_.z_ == 4, "Axis scale");
    tool.Cancel();
    Check(tool.PointerDown(camera, size, {200, 300}), "Ring capture failed");
    tool.PointerMove(camera, size, {200, 250});
    Check(node.scale_.x_ == -1 && node.scale_.y_ == 1.5f && node.scale_.z_ == 2, "Ring scale");
    tool.SetMode(Mode::TRANSLATE);
    Check(node.scale_.x_ == -2 && tool.Active() == Handle::NONE, "Mode switch did not cancel");

    /*
     * Preserve affine shear and the underlying TRS representation on imported nodes.
     */
    node.matrix_       = {1, 0, 0, 0, 0.2f, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto initial = node.matrix_;
    Check(tool.PointerDown(camera, size, {245, 200}), "Matrix capture failed");
    tool.PointerMove(camera, size, {295, 200});
    Check(
        std::abs((*node.matrix_)[12] - 0.5f) < 1e-5f && (*node.matrix_)[4] == 0.2f,
        "Affine matrix translation lost shear");
    tool.Cancel();
    Check(node.matrix_ == initial, "Matrix rollback failed");
}

/**
 * @brief Check the original quarter arcs through the XY plane in both projections.
 * @param renderer Raster device for checking coverage against the hit positions.
 */
void CheckRotationArcs(Isolated& renderer) {
    constexpr PixelSize size{400, 400};
    PerspectiveCamera   perspective{60, .01f, 100};
    OrthographicCamera  ortho{-2, 2, 2, -2, .01f, 100};
    Scene               scene;
    const auto          node = scene.CreateChild<Object3D>();
    const auto          tool = scene.CreateChild<Transformer>(node);
    tool->SetMode(Mode::ROTATE);
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &ortho}) {
        camera->position_.Set(0, 0, 4);
        camera->LookAt(0, 0, 0);
        for (int i = 0; i <= 9; ++i) {
            const auto angle = i * std::numbers::pi_v<float> / 18;
            const Vec2 point{200 + 70 * std::cos(angle), 200 - 70 * std::sin(angle)};
            Check(tool->Pick(*camera, size, point) == Handle::ROTATE_Z, "Incomplete facing arc");
        }
        Check(tool->Pick(*camera, size, {150, 250}) == Handle::NONE, "Idle arc became a full ring");
        const auto front = renderer.RenderToImage(scene, *camera, size);
        Check(Pixel(front, 150, 250) == 0, "Idle rotation drew an extra quadrant");

        /*
         * The blue arc crosses the old area cutoff on both sides of the
         * horizon. Follow a sample at 30 degrees even at zero elevation.
         */
        camera->up_.Set(0, 0, 1);
        camera->position_.Set(4, 0, 0);
        camera->LookAt(0, 0, 0);
        Check(tool->Pick(*camera, size, {270, 200}) == Handle::ROTATE_X, "Covered X endpoint");
        camera->position_.Set(0, 4, 0);
        camera->LookAt(0, 0, 0);
        Check(tool->Pick(*camera, size, {130, 200}) == Handle::ROTATE_Y, "Covered Y endpoint");
        for (const float z : {-.6f, -.48f, -.01f, 0.f, .01f, .48f, .6f}) {
            camera->position_.Set(3, 3, z);
            camera->LookAt(0, 0, 0);
            const auto y =
                200 + 70 * std::cos(std::numbers::pi_v<float> / 12) * z / std::sqrt(18 + z * z);
            Check(
                tool->Pick(*camera, size, {182, y}) == Handle::ROTATE_Z, "Grazing Z arc lost hit");
            const auto image = renderer.RenderToImage(scene, *camera, size);
            Check(Pixel(image, 182, int(y), 2) > 120, "Grazing Z arc lost pixels");
        }
        camera->position_.Set(3, 3, 0);
        camera->LookAt(0, 0, 0);
        Check(tool->Pick(*camera, size, {235, 151}) == Handle::ROTATE_X, "Missing X arc");
        Check(tool->Pick(*camera, size, {165, 151}) == Handle::ROTATE_Y, "Missing Y arc");
        Check(tool->PointerDown(*camera, size, {175, 200}), "Missing edge-on capture");
        Check(tool->Active() == Handle::ROTATE_Z, "Wrong edge-on handle");
        Check(tool->PointerMove(*camera, size, {225, 200}), "Edge-on turn failed");
        Check(std::abs(node->rotation_.z_ - 50.f / 70.f) < 1e-4f, "Unstable edge-on drag");
        tool->Cancel();
    }
}

/**
 * @brief Exercise real pointer transactions under both native camera projections.
 */
void CheckInput() {
    /*
     * Each world unit spans 100 logical pixels at the initial pivot in both views.
     */
    constexpr PixelSize size{400, 400};
    PerspectiveCamera   perspective{90, 0.01f, 200};
    OrthographicCamera  ortho{-2, 2, 2, -2, 0.01f, 200};
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &ortho}) {
        camera->position_.Set(0, 0, 2);
        camera->LookAt(0, 0, 0);
        Scene              scene;
        const auto         node = scene.CreateChild<Object3D>();
        const auto         tool = scene.CreateChild<Transformer>(node);
        std::vector<Stage> events;
        tool->on_change_ = [&](Stage stage, Handle) { events.push_back(stage); };

        /*
         * Capture keeps its original axis and rejects competing fingers. Escape
         * restores only the edited property, even when dragged outside the view.
         */
        Check(tool->PointerMove(*camera, size, {245, 200}), "Hover did not request repaint");
        Check(tool->Hovered() == Handle::MOVE_X, "Unexpected X hover");
        Check(tool->PointerDown(*camera, size, {245, 200}, 7), "X capture failed");
        Check(!tool->PointerDown(*camera, size, {245, 200}, 9), "Second capture acquired");
        Check(!tool->PointerMove(*camera, size, {285, 160}, 9), "Other finger mutated X");
        Check(!tool->PointerUp(9), "Other finger committed gesture");
        Check(tool->PointerMove(*camera, size, {445, 80}, 7), "Outside motion ignored");
        Check(
            std::abs(node->position_.x_ - 2) < 1e-4f && node->position_.y_ == 0,
            "Wrong world distance or unconstrained translation");
        Check(tool->Cancel() && node->position_.x_ == 0, "Cancel left partial translation");
        Check(
            events == std::vector{Stage::BEGIN, Stage::CHANGE, Stage::CANCEL},
            "Wrong gesture notification sequence");

        /*
         * A plane drag must subtract its initial grab position. The screen
         * handle also works on a parent with rotation and nonuniform scale.
         */
        Check(tool->PointerDown(*camera, size, {218, 182}), "XY capture failed");
        Check(tool->Active() == Handle::MOVE_XY, "Incorrect plane");
        tool->PointerMove(*camera, size, {268, 207});
        Check(
            std::abs(node->position_.x_ - 0.5f) < 1e-5f &&
                std::abs(node->position_.y_ + 0.25f) < 1e-5f,
            "Plane grab offset lost");
        Check(tool->PointerUp() && events.back() == Stage::END, "Plane commit failed");
        node->position_    = {};
        node->rotation_.z_ = std::numbers::pi_v<float> * 0.5f;
        node->scale_       = {2, 3, 1};
        const auto child   = node->CreateChild<Object3D>();
        tool->Attach(child);
        Check(tool->PointerDown(*camera, size, {279, 121}), "Screen capture failed");
        tool->PointerMove(*camera, size, {309, 101});
        const auto world = child->WorldPosition();
        Check(
            std::abs(world.x_ - 0.30f) < 1e-5f && std::abs(world.y_ - 0.20f) < 1e-5f,
            "Parent-space translation lost");
        tool->Cancel();
        tool->Attach(node);
        node->rotation_ = {};
        node->scale_    = {1, 1, 1};

        CheckRotationAndScale(*tool, *node, *camera, size);
    }
}

/**
 * @brief Verify that one oblique view exposes all fourteen distinct constraints.
 */
void CheckRays() {
    Scene               scene;
    const auto          target = scene.CreateChild<Object3D>();
    const auto          tool   = scene.CreateChild<Transformer>(target);
    constexpr PixelSize size{480, 360};
    PerspectiveCamera   camera{48, 0.01f, 1000};
    camera.position_.Set(4, 3, 6);
    camera.LookAt(0, 0, 0);
    Raycaster            ray;
    std::array<bool, 15> found{};
    for (int y = 72; y <= 288; y += 2) {
        for (int x = 132; x <= 348; x += 2) {
            const Vec2 point{float(x), float(y)};
            const auto handle = tool->Pick(camera, size, point);
            if (handle == Handle::NONE || found[int(handle)]) {
                continue;
            }

            /*
             * Verify the same logical pixel using both a direct object query and
             * the full scene traversal, including the returned owning reference.
             */
            const Vec2 ndc{2 * point.x_ / size.width_ - 1, 1 - 2 * point.y_ / size.height_};
            ray.SetFromCamera(ndc, camera, size);
            const auto hits = ray.IntersectObject(scene);
            Check(
                hits.size() == 1 && hits.front().control_handle_ == handle &&
                    hits.front().object_owner_.get() == tool.get(),
                "Ray picked a different handle");
            Raycaster manual{ray.Origin(), ray.Direction()};
            manual.SetCamera(camera, size);
            const auto direct = manual.IntersectObject(tool);
            Check(direct.size() == 1 && direct[0].control_handle_ == handle, "Manual ray");
            manual.far_ = direct[0].distance_ * 0.9;
            Check(manual.IntersectObject(tool).empty(), "Ray ignored far distance");
            found[int(handle)] = true;
        }
    }
    Check(std::count(found.begin(), found.end(), true) == 14, "Some handles were unreachable");

    /*
     * A parallel ray cannot hit the control plane. Changing the ray resets
     * the last view's dimensions, preserving the old world-only query behavior.
     */
    ray.Set({0, 0, 2}, {1, 0, 0});
    OrthographicCamera ortho{-2, 2, 1.5f, -1.5f, 0.01f, 200};
    ortho.position_.Set(0, 0, 5);
    ortho.LookAt(0, 0, 0);
    ray.SetCamera(ortho, size);
    Check(ray.IntersectObject(scene).empty(), "Parallel ray falsely hit a handle");
    ray.SetFromCamera({0.1875f, 0}, ortho, size);
    const auto hit = ray.IntersectObject(scene);
    Check(
        hit.size() == 1 && hit.front().control_handle_ == Handle::MOVE_X &&
            std::abs(hit.front().distance_ - 5) < 1e-5,
        "Orthographic ray miss");
    ray.SetFromCamera({0.1875f, 0}, ortho, 4.0f / 3);
    Check(ray.IntersectObject(scene).empty(), "Aspect-only ray inherited stale pixel size");
}

/**
 * @brief Verify bounded overlay resources, placement and automatic release.
 */
void CheckPlan() {
    Scene             scene;
    PerspectiveCamera camera{45, 0.1f, 100};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    SceneView          view{scene, camera};
    auto               target = std::make_shared<Object3D>();
    const auto         tool   = scene.CreateChild<Transformer>(target);
    Detail::Compositor compositor;

    /*
     * Capture geometry identity before finishing the frame. Zoom, distance and
     * uniform opacity must not require a new vertex buffer.
     */
    const auto inspect = [&](bool present) {
        const auto& frame = compositor.Build(view, {400, 400}, 1, {0, 0, 0, 0});
        Check(frame.draws_.size() == std::size_t(present), "Unexpected overlay packet count");
        std::shared_ptr<const Geometry> geometry;
        if (present) {
            const auto& draw = frame.draws_.front();
            Check(
                !draw.cast_shadow_ && !draw.receive_shadow_ && draw.Material().Transparent(),
                "Gizmo changed depth or shadow routing");
            geometry = draw.geometry_;
        }
        compositor.Finish(true);
        return geometry;
    };
    const auto original = inspect(true);
    camera.SetZoom(2);
    camera.position_.z_ = 9;
    tool->SetOpacity(0.5f);
    Check(original == inspect(true), "Camera dolly or opacity reallocated geometry");
    tool->SetEnabled(false);
    inspect(false);
    tool->SetEnabled(true);
    target.reset();
    Check(!tool->Target(), "Transformer retained its target");
    inspect(false);
}

/**
 * @brief Compare the entire isolated control across projections, zoom levels and DPI.
 * @param renderer Explicit GPU device.
 */
void CheckSize(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto          target = scene.CreateChild<Object3D>();
    const auto          tool   = scene.CreateChild<Transformer>(target);
    constexpr PixelSize size{320, 320};
    PerspectiveCamera   perspective{60, 0.01f, 10000};
    OrthographicCamera  ortho{-4, 4, 4, -4, 0.01f, 10000};
    Image               reference;
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &ortho}) {
        for (float distance : {1.0f, 10.0f, 1000.0f}) {
            camera->position_.Set(0, 0, distance);
            camera->LookAt(0, 0, 0);
            for (float zoom : {0.25f, 1.0f, 5.0f}) {
                camera->SetZoom(zoom);
                const auto image = renderer.RenderToImage(scene, *camera, size);
                if (reference.pixels_.empty()) {
                    reference = image;
                }
                if (image.pixels_ != reference.pixels_) {
                    const auto different = std::mismatch(
                        image.pixels_.begin(), image.pixels_.end(), reference.pixels_.begin());
                    std::cerr << "ortho=" << camera->IsOrthographic() << " distance=" << distance
                              << " zoom=" << zoom
                              << " byte=" << different.first - image.pixels_.begin()
                              << " actual=" << int(*different.first)
                              << " reference=" << int(*different.second) << '\n';
                    throw std::runtime_error("Control size changed with projection");
                }
                Check(
                    Pixel(image, 230, 160, 0) > 220 && Pixel(image, 230, 160, 1) < 80,
                    "Missing red scale knob");
                Check(Pixel(image, 160, 90, 1) > 150, "Missing green scale knob");
                Check(
                    Pixel(image, 160, 260) > 100 && Pixel(image, 160, 263) == 0,
                    "Incorrect ring radius");
            }
        }
        const auto image = renderer.RenderToImage(scene, *camera, {640, 640}, 2);
        Check(
            Pixel(image, 460, 320, 0) > 220 && Pixel(image, 320, 520) > 100,
            "DPI changed logical dimensions");
    }
}

/**
 * @brief Verify layer, visibility, depth and explicit enable gates on the GPU.
 * @param renderer Device under test.
 */
void CheckVisibility(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    PerspectiveCamera camera{60, 0.1f, 100};
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    constexpr PixelSize size{320, 320};
    const auto          target = scene.CreateChild<Object3D>();
    const auto          tool   = scene.CreateChild<Transformer>(target);
    const auto          hidden = [&] {
        const auto image = renderer.RenderToImage(scene, camera, size);
        Check(
            std::ranges::all_of(image.pixels_, [](auto byte) { return byte == 0; }),
            "Invisible control produced fragments");
        Check(tool->Pick(camera, size, {230, 160}) == Handle::NONE, "Invisible control picked");
    };
    tool->visible_ = false;
    hidden();
    tool->visible_ = true;
    tool->layers_.Set(2);
    hidden();
    tool->layers_.Set(0);
    target->position_.z_ = 4;
    hidden();
    target->position_.z_ = 0;
    tool->SetEnabled(false);
    hidden();
    tool->SetEnabled(true);

    /*
     * An opaque foreground object may occlude the pivot, never the editor overlay.
     */
    MeshBasicMaterial black;
    black.color_   = {0, 0, 0, 1};
    const auto box = scene.CreateChild<Mesh>(Geometry::Box(), black);
    box->scale_.Set(3, 3, 1);
    const auto image = renderer.RenderToImage(scene, camera, size);
    Check(Pixel(image, 230, 160, 0) > 220, "Control was hidden by scene depth");
}

/**
 * @brief Test a fresh helper attachment against a foreground mesh in the document.
 * @param renderer Explicit GPU under test.
 */
void CheckHelperDepth(Isolated& renderer) {
    constexpr PixelSize size{320, 320};
    Scene               document;
    Scene               guides;
    guides.guide_depth_ = true;
    guides.background_  = Color{0, 0, 0, 0};
    MeshBasicMaterial black;
    black.color_        = {0, 0, 0, 1};
    const auto cover    = document.CreateChild<Mesh>(Geometry::Box(), black);
    cover->position_.z_ = 2;
    cover->scale_.Set(3, 3, 1);
    const auto         horizontal = guides.CreateChild<Axis>(Vec3{0, 0, 1}, Vec3{1, 0, 1});
    const auto         vertical   = guides.CreateChild<Axis>(Vec3{0, 1, 0}, Vec3{0, 0, 0});
    PerspectiveCamera  perspective{60, .1f, 100};
    OrthographicCamera ortho{-2, 2, 2, -2, .1f, 100};
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &ortho}) {
        camera->position_.Set(0, 0, 4);
        camera->LookAt(0, 0, 0);
        ViewGroup layers;
        layers.Add(SceneView(document, *camera));
        layers.Add(SceneView(guides, *camera));
        horizontal->position_.z_ = 0;
        const auto first         = renderer.RenderToImage(layers, size);
        Check(Pixel(first, 160, 160, 0) > 200, "Far helper or document occluded near start");
        horizontal->position_.z_ = -2;
        const auto second        = renderer.RenderToImage(layers, size);
        Check(
            Pixel(second, 160, 160, 0) < 140 && Pixel(second, 160, 160, 1) > 150,
            "Helper depth did not follow the nearest endpoint");
    }
}

/**
 * @brief Verify directed endpoints at different depths, shared translation and normal sliding.
 */
void CheckAxisAndHaft() {
    Scene               scene;
    constexpr PixelSize size{400, 400};
    PerspectiveCamera   camera{90, 0.01f, 200};
    camera.position_.Set(0, 0, 2);
    camera.LookAt(0, 0, 0);
    const auto axis = scene.CreateChild<Axis>(Vec3{-1, 0, 0}, Vec3{2, 0, -2});
    Check(axis->PointerDown(camera, size, {100, 200}), "Start not picked");
    axis->PointerMove(camera, size, {150, 180});
    Check(
        std::abs(axis->GetStart().x_ + 0.5f) < 1e-5f && axis->GetTarget().x_ == 2,
        "Start moved both points");
    axis->Cancel();
    Check(axis->PointerDown(camera, size, {300, 200}), "Target not picked");
    axis->PointerMove(camera, size, {350, 200});
    Check(
        std::abs(axis->GetTarget().x_ - 3) < 1e-5f && axis->GetStart().x_ == -1,
        "Target applied wrong depth");
    axis->Cancel();
    Check(axis->PointerDown(camera, size, {200, 200}), "Axis shaft not picked");
    axis->PointerMove(camera, size, {200, 150});
    Check(
        axis->Active() == Handle::AXIS_LINE && std::abs(axis->GetStart().y_ - 0.5f) < 1e-5f &&
            axis->GetStart().y_ == axis->GetTarget().y_,
        "Line drag changed segment direction");
    axis->Cancel();

    /*
     * Query a true world point at the far endpoint rather than the start plane.
     */
    Raycaster ray;
    ray.SetFromCamera({0.5f, 0}, camera, size);
    const auto hits = ray.IntersectObject(scene);
    Check(
        hits.size() == 1 && hits[0].control_handle_ == Handle::AXIS_TARGET &&
            std::abs(hits[0].point_.z_ + 2) < 1e-5f,
        "Axis endpoint ray depth");
    /*
     * One endpoint behind the eye may clip the shaft, but cannot suppress
     * the other visible endpoint or create a phantom knob on the near plane.
     */
    axis->SetData({-1, 0, 0}, {1, 0, 3});
    Check(
        axis->Pick(camera, size, {100, 200}) == Handle::AXIS_START,
        "Clipping lost the visible endpoint");
    Check(
        axis->Pick(camera, size, {200, 200}) == Handle::AXIS_LINE,
        "Clipping lost the visible shaft");
    axis->SetData({0, 0, 3}, {1, 0, 4});
    Check(axis->Pick(camera, size, {200, 200}) == Handle::NONE, "Invisible shaft acquired input");
    axis->SetEnabled(false);
    const auto haft = scene.CreateChild<Haft>(Vec3{}, Vec3{2, 0, 0});
    ray.SetFromCamera({0.15f, 0}, camera, size);
    const auto pick = ray.IntersectObject(scene);
    Check(pick.size() == 1 && pick.front().control_handle_ == Handle::HAFT, "Haft ray");
    Check(haft->PointerDown(camera, size, {230, 200}), "Haft ball not picked");
    haft->PointerMove(camera, size, {280, 90});
    Check(
        std::abs(haft->position_.x_ - 0.5f) < 1e-5f && haft->position_.y_ == 0,
        "Haft left the constrained direction");
    haft->Cancel();
    Check(haft->position_.x_ == 0, "Haft cancel failed");
    haft->SetPositionInfo({}, {0, 0, -1});
    Check(!haft->PointerDown(camera, size, {200, 200}), "Collapsed normal captured the pointer");
}

/**
 * @brief Verify passive guides, depth classification, near clipping and screen stability.
 * @param renderer Explicit native GPU under test.
 */
void CheckGuides(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    constexpr PixelSize size{320, 320};
    PerspectiveCamera   camera{60, 0.1f, 100};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    const auto marker = scene.CreateChild<Cursor>();
    const auto first  = renderer.RenderToImage(scene, camera, size);
    Check(
        std::ranges::any_of(first.pixels_, [](auto value) { return value > 50; }),
        "Cursor was not drawn");
    camera.position_.z_ = 17;
    camera.SetZoom(3);
    Check(
        first.pixels_ == renderer.RenderToImage(scene, camera, size).pixels_,
        "Cursor changed size after dolly or zoom");
    marker->SetEnabled(false);

    /*
     * An opaque black blocker splits the outline into a hidden left half and
     * a visible right half. Disabling the hidden tint must preserve the right.
     */
    camera.SetZoom(1);
    camera.position_.Set(0, 0, 4);
    const auto box     = scene.CreateChild<BoundBox>();
    box->hidden_color_ = {1, 0, 0, 1};
    box->color_        = {0, 1, 0, 1};
    MeshBasicMaterial black;
    black.color_       = {0, 0, 0, 1};
    const auto blocker = scene.CreateChild<Mesh>(Geometry::Box(), black);
    blocker->position_.Set(-1, 0, 2);
    blocker->scale_.Set(2, 3, 0.3f);
    const auto edges = renderer.RenderToImage(scene, camera, size);
    int        red   = 0;
    int        green = 0;
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < size.width_; ++x) {
            red += x < 155 && Pixel(edges, x, y, 0) > 40;
            green += x > 165 && Pixel(edges, x, y, 1) > 40;
        }
    }
    Check(red > 20 && green > 20, "Missing occluded or visible selection edges");
    blocker->visible_ = false;
    camera.position_.Set(0, 0, 1.05f);
    const auto clipped = renderer.RenderToImage(scene, camera, size);
    Check(
        std::ranges::any_of(clipped.pixels_, [](auto v) { return v > 20; }),
        "Near plane removed visible portions of crossing edges");
    Raycaster ray;
    ray.SetFromCamera({0, 0}, camera, size);
    ray.visible_only_ = true;
    Check(ray.IntersectObject(scene).empty(), "Passive guide took pointer ownership");

    /*
     * Put the visible cursor and a projected box edge directly over a mesh.
     * Both guides must allow scene selection to reach the underlying geometry.
     */
    camera.position_.Set(0, 0, 4);
    blocker->position_.Set(0, 0, 0);
    blocker->visible_ = true;
    marker->SetEnabled(true);
    box->SetBox({
        {0, -1, -1},
        {1,  1,  1}
    });
    ray.SetFromCamera({0, 0}, camera, size);
    const auto meshHits = ray.IntersectObject(scene);
    Check(
        !meshHits.empty() && std::ranges::all_of(
                                 meshHits,
                                 [&](const auto& hit) {
                                     return hit.object_ == blocker.get() &&
                                            hit.control_handle_ == ControlHandle::NONE;
                                 }),
        "Cursor or bounds intercepted mesh selection");
    blocker->visible_ = false;
    marker->SetEnabled(false);

    /*
     * Reinsert the box after the control. The foreground hit area must remain
     * unobstructed by a depth-tested edge in either DOM order.
     */
    scene.CreateChild<Transformer>(box);
    scene.CreateChild<BoundBox>();
    SceneView          view{scene, camera};
    Detail::Compositor compositor;
    const auto&        frame = compositor.Build(view, size, 1, {0, 0, 0, 0});
    Check(
        frame.draws_.size() == 5 && !frame.draws_.back().geometry_->Colors().empty(),
        "Selection edges overpainted an interactive handle");
    compositor.Finish(true);
}

/**
 * @brief Save a selected object in two editor views.
 * @param renderer Explicitly selected GPU device.
 * @param directory Output directory for native captures.
 */
void Preview(Isolated& renderer, const std::filesystem::path& directory) {
    /*
     * The tool must remain visible over the selected solid object.
     */
    Scene scene;
    scene.background_ = Color{0.011f, 0.017f, 0.031f, 1};
    scene.SetMsaaSamples(1);
    const auto grid = scene.CreateChild<Coordinate>();
    grid->SetPlanes(false, true, false);
    grid->max_distance_ = 54;
    grid->grid_color_   = 0xa8bad1;
    grid->grid_width_   = 0.65f;
    grid->grid_alpha_   = 0.25f;
    grid->axis_alpha_   = 0.95f;
    grid->x_color_      = 0xff6056;
    grid->y_color_      = 0x44ee97;
    grid->z_color_      = 0x539fff;
    MeshStandardMaterial enamel;
    enamel.color_     = {0.69f, 0.79f, 0.97f, 1};
    enamel.roughness_ = 0.28f;
    enamel.metalness_ = 0.17f;
    const auto box    = scene.CreateChild<Mesh>(Geometry::Box(), enamel);
    box->position_.Set(0, 0.5f, 0);
    const auto control = scene.CreateChild<Transformer>(box);
    control->SetSize(128);
    scene.CreateChild<AmbientLight>(Color{0.42f, 0.56f, 0.96f}, 0.65f);
    scene.CreateChild<DirectionalLight>(Color{1, 0.93f, 0.85f}, 3.5f)->position_.Set(-4, 6, 3);
    scene.CreateChild<DirectionalLight>(Color{0.31f, 0.72f, 1}, 4.5f)->position_.Set(2, 3, -3);
    PerspectiveCamera camera{38};
    camera.position_.Set(4.6f, 3.6f, 6.7f);
    camera.LookAt(0, 0.5f, 0);
    constexpr PixelSize size{960, 600};
    renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true});
    std::filesystem::create_directories(directory);
    Detail::WritePng(
        renderer.RenderToImage(scene, camera, size), directory / "perspective.png", true);
    OrthographicCamera ortho{-4, 4, 2.5f, -2.5f, 0.1f, 100};
    ortho.position_ = camera.position_;
    ortho.LookAt(0, 0.5f, 0);
    Detail::WritePng(
        renderer.RenderToImage(scene, ortho, size), directory / "orthographic.png", true);

    /*
     * Include all five controls in one capture. Place additional guides away
     * from the selected object's handles so individual thicknesses are legible.
     */
    const auto bounds = scene.CreateChild<BoundBox>();
    bounds->SetFromObject(*box);
    bounds->scale_.Set(1.12f, 1.12f, 1.12f);
    bounds->position_.y_ = -0.06f;
    scene.CreateChild<Axis>(Vec3{-3.2f, 0.3f, 0}, Vec3{-1.9f, 1.7f, 0});
    scene.CreateChild<Haft>(Vec3{2.1f, 0, 0}, Vec3{0, 1, 0});
    scene.CreateChild<Cursor>(Vec3{2.1f, 1.45f, 0});
    Detail::WritePng(renderer.RenderToImage(scene, camera, size), directory / "guides.png", true);
}

}

/**
 * @brief Run all checks with the requested device, rejecting any backend substitution.
 * @param argc Number of command-line arguments.
 * @param argv Backend, optional PNG output directory and optional ANGLE directory.
 * @return Zero only when every device check succeeded.
 */
int main(int argc, char** argv) try {
    using namespace XOS::Nerion;
    Check(argc >= 2 && argc <= 4, "Expected BACKEND [OUTPUT_DIRECTORY] [ANGLE_DIRECTORY]");

    /*
     * Each invocation checks a single explicitly selected native device.
     */
    IsolatedOptions        options;
    const std::string_view name{argv[1]};
    if (name == "metal") {
        options.backend_ = Backend::METAL;
    } else if (name == "gles") {
        options.backend_ = Backend::GLES;
    } else if (name == "vulkan") {
        options.backend_ = Backend::VULKAN;
    } else if (name == "d3d12") {
        options.backend_ = Backend::D3D12;
    } else {
        throw std::invalid_argument("Unknown raster backend");
    }
    if (argc == 4) {
        options.angle_library_directory_ = argv[3];
    }
    CheckInput();
    CheckAxisAndHaft();
    CheckRays();
    CheckPlan();
    Isolated renderer{options};
    Check(renderer.GetBackend() == options.backend_, "Unexpected renderer backend");
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 0});
    CheckRotationArcs(renderer);
    CheckSize(renderer);
    CheckVisibility(renderer);
    CheckHelperDepth(renderer);
    CheckGuides(renderer);

    /*
     * The image export is optional so build agents can run without a writable
     * repository checkout.
     */
    if (argc >= 3) {
        Preview(renderer, argv[2]);
    }
    std::cout << name << " transformer checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
