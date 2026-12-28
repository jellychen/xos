/**
 * @file overlay-tests.cc
 * @brief Read back a small GPU edit cage to catch depth, orientation and coverage regressions.
 */
#include "app/sr3d/components/module/dashboard/xray-style.h"
#include "components/nerion/isolated.h"
#include "components/nerion/renderable/line-2.h"
#include "components/nerion/renderable/line.h"
#include "components/nerion/renderable/points.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/material/inspect.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/primitives.h"
#include "components/nerion/scene/scene.h"
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace XOS::Nerion;

/**
 * @brief Verify the dense through-selection policy without uploading a million faces.
 */
void CheckXrayRestore() {
    std::vector<Vertex> vertices(3);
    vertices[1].position_.x_ = 1;
    vertices[2].position_.y_ = 1;
    std::vector<std::uint32_t> triangles(3'000'000);
    for (std::size_t i = 0; i < triangles.size(); i += 3) {
        triangles[i + 1] = 1;
        triangles[i + 2] = 2;
    }
    auto surface = std::make_shared<Geometry>(
        PrimitiveTopology::TRIANGLES, std::move(vertices), std::move(triangles));
    Scene               scene;
    MeshInspectMaterial clay;
    const auto          solid  = scene.CreateChild<Mesh>(surface, clay);
    clay.transparent_          = true;
    clay.opacity_              = .75f;
    clay.depth_write_override_ = false;
    const auto  glass          = solid->CreateChild<Mesh>(surface, clay);
    {
        XOS::Sr3d::Detail::XrayStyle active(solid, false, true);
        const auto& a = solid->GetMaterial();
        const auto& b = glass->GetMaterial();
        if (!a.force_single_pass_ || !a.Transparent() || !a.DepthWrite() || b.force_single_pass_ ||
            !b.DepthWrite()) {
            throw std::runtime_error("Dense X-ray pass or depth policy changed");
        }
    }
    const auto& a = solid->GetMaterial();
    const auto& b = glass->GetMaterial();
    if (a.force_single_pass_ || a.Transparent() || a.opacity_ != 1 || a.depth_write_override_ ||
        b.force_single_pass_ || !b.transparent_ || b.opacity_ != .75f ||
        b.depth_write_override_ != false) {
        throw std::runtime_error("X-ray leaked material overrides after exit");
    }
    auto original = std::make_shared<MeshMaterial>(MeshBasicMaterial{});
    solid->SetMaterial(original);
    solid->materials_.push_back(*original);
    for (bool through : {false, true}) {
        {
            XOS::Sr3d::Detail::XrayStyle active(solid, true, through);
            if (!solid->GetMaterial().Inspect() || solid->GetMaterial().Transparent() != through ||
                original->Inspect() || !solid->materials_.empty()) {
                throw std::runtime_error("Inspect mutated shared material or lost X-ray");
            }
        }
        if (&solid->GetMaterial() != original.get() || solid->materials_.size() != 1 ||
            solid->materials_.front().Inspect() || glass->GetMaterial().opacity_ != .75f) {
            throw std::runtime_error("Inspect did not restore grouped or shared materials");
        }
    }
}

/**
 * @brief Compare the split index stream with packed geometry across revisions and undo.
 * @param renderer Device used for both readbacks.
 */
void CheckFixedTriangles(Isolated& renderer) {
    const auto layout =
        std::make_shared<const TriangleLayout>(4, std::vector<std::uint32_t>{0, 1, 2, 2, 3, 0});
    const auto render = [&](const std::shared_ptr<Geometry>& geometry) {
        Scene              scene;
        OrthographicCamera camera{-1, 1, 1, -1};
        camera.position_.z_ = 5;
        scene.CreateChild<Mesh>(geometry, MeshInspectMaterial{});
        return renderer.RenderToImage(scene, camera, {128, 128}).pixels_;
    };
    std::vector<Vertex> vertices(4);
    vertices[0].position_ = {-.7f, -.7f, 0};
    vertices[1].position_ = {.7f, -.7f, 0};
    vertices[2].position_ = {.7f, .7f, 0};
    vertices[3].position_ = {-.7f, .7f, 0};
    const std::vector<Color> colors(4, {.3f, .5f, .8f, 1.f});
    const auto               revision = [&] {
        return std::make_shared<Geometry>(
            layout, std::vector<Vertex>(vertices), std::vector<Color>(colors));
    };
    const auto packed = [&] {
        return std::make_shared<Geometry>(
            std::vector<Vertex>(vertices),
            std::vector<std::uint32_t>(layout->Indices().begin(), layout->Indices().end()),
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::vector<Color>(colors));
    };
    const auto requireInvalid = [](const auto& build) {
        try {
            build();
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Accepted invalid fixed mesh");
    };
    requireInvalid([] { TriangleLayout(4, {0, 1, 4}); });
    requireInvalid([] { TriangleLayout(4, {0, 1}); });
    requireInvalid([&] { Geometry(layout, std::vector<Vertex>(3), {}); });
    requireInvalid([&] { Geometry(layout, std::vector<Vertex>(4), std::vector<Color>(2)); });
    const auto first  = revision();
    const auto before = render(first);
    if (first->DrawElementCount() != 6 || before != render(packed())) {
        throw std::runtime_error("Fixed index buffer differs from packed mesh");
    }
    vertices[2].position_.x_ = -.2f;
    const auto second        = revision();
    const auto after         = render(second);
    if (before == after || after != render(packed()) || before != render(first)) {
        throw std::runtime_error("Mesh revision or undo read stale geometry");
    }
    second->Translate(.1f, 0, 0);
    if (second->Indices().size() != 6 || render(first) != before) {
        throw std::runtime_error("Editing a revision lost connectivity or changed its sibling");
    }
}

/**
 * @brief Check the red channel away from the antialiased boundary of a white primitive.
 * @param image Top-down linear RGBA readback.
 * @param x Pixel column.
 * @param y Pixel row.
 * @param lit Whether a marker or stroke should cover this pixel.
 */
void CheckPixel(const Image& image, int x, int y, bool lit) {
    const auto red = image.pixels_.at(4 * (y * image.size_.width_ + x));
    if ((lit && red < 190) || (!lit && red > 16)) {
        throw std::runtime_error(
            "Unexpected cage coverage at " + std::to_string(x) + ", " + std::to_string(y) +
            " with red " + std::to_string(red));
    }
}

/**
 * @brief Use a sloped occluder, a front point, a rear point and two crossing depth ranges.
 * @param renderer Local graphics device.
 * @param samples Camera sample count.
 * @param perspective Use a perspective camera with the same framing at Z = 0.
 */
void CheckOverlay(Isolated& renderer, unsigned samples, bool perspective) {
    Scene scene;
    scene.SetMsaaSamples(samples);
    scene.background_ = Color{0, 0, 0, 1};
    OrthographicCamera flat{-1, 1, 1, -1};
    PerspectiveCamera  lens{22.619865f};
    Camera&    camera = perspective ? static_cast<Camera&>(lens) : static_cast<Camera&>(flat);
    const auto point  = [perspective](float x, float y, float z) {
        const float scale = perspective ? (5 - z) / 5 : 1;
        return Vec3{x * scale, y * scale, z};
    };
    camera.position_.z_ = 5;
    MeshBasicMaterial wall;
    wall.color_                                                        = {0, 0, 0, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), wall)->rotation_.y_ = .68f;
    std::vector<LineSegment> lines{
        {point(-.6f,  .75f,  1.2f), point(.6f,  .75f,  .8f)},
        {point(-.6f, -.75f, -1.2f), point(.6f, -.75f, -.8f)}
    };
    LineMaterial style;
    style.width_       = 3;
    style.compact_     = true;
    style.antialias_   = true;
    style.transparent_ = true;
    style.depth_write_ = false;
    const auto edges =
        scene.CreateChild<Line2>(std::make_shared<Geometry>(std::move(lines)), style);
    edges->frustum_culled_ = false;
    edges->render_order_   = 2;

    // The dense path uses native indexed lines and pixel-sized markers. Align
    // the centers with framebuffer samples, away from the large disks below.
    std::vector<Vertex> vertices(4);
    vertices[0].position_ = point(-.6f, .3671875f, 1);
    vertices[1].position_ = point(.6f, .3671875f, 1);
    vertices[2].position_ = point(-.6f, -.3828125f, -1);
    vertices[3].position_ = point(.6f, -.3828125f, -1);
    LineBasicMaterial line;
    line.fog_                  = false;
    line.transparent_          = true;
    line.depth_write_override_ = false;
    auto wire                  = scene.CreateChild<Line>(
        std::make_shared<Geometry>(
            PrimitiveTopology::LINE_SEGMENTS,
            std::move(vertices),
            std::vector<std::uint32_t>{0, 1, 2, 3}),
        line);
    wire->frustum_culled_ = false;
    wire->render_order_   = 2;
    PointsMaterial ink;
    ink.surface_marker_   = true;
    ink.transparent_      = true;
    ink.depth_write_      = false;
    ink.size_attenuation_ = false;
    ink.size_             = .5f;
    std::vector<PointVertex> samplesAtCenters{
        {point(.2578125f, .2421875f, 1)}, {point(-.2421875f, .2421875f, -1)}};
    auto pixels =
        scene.CreateChild<Points>(std::make_shared<Geometry>(std::move(samplesAtCenters)), ink);
    pixels->frustum_culled_ = false;
    pixels->render_order_   = 6;
    ink.size_               = 16;
    std::vector<PointVertex> centers{{point(0, 0, 0)}, {point(0, .5f, -1)}, {point(0, -.5f, 1)}};
    auto points = scene.CreateChild<Points>(std::make_shared<Geometry>(std::move(centers)), ink);
    points->frustum_culled_ = false;
    points->render_order_   = 7;
    const auto solid        = renderer.RenderToImage(scene, camera, {128, 128});
    CheckPixel(solid, 64, 16, true);
    CheckPixel(solid, 64, 112, false);
    CheckPixel(solid, 64, 32, false);
    CheckPixel(solid, 64, 96, true);
    CheckPixel(solid, 70, 102, false);
    CheckPixel(solid, 85, 40, true);
    CheckPixel(solid, 85, 88, false);
    CheckPixel(solid, 80, 48, true);
    CheckPixel(solid, 48, 48, false);
    if (renderer.GetBackend() == Backend::METAL) {
        // One center test must expose the complete circle on the sloping surface.
        CheckPixel(solid, 59, 64, true);
        CheckPixel(solid, 68, 64, true);
        CheckPixel(solid, 70, 70, false);
    }
    points->material_.depth_test_ = false;
    edges->material_.depth_test_  = false;
    pixels->material_.depth_test_ = false;
    wire->material_.depth_test_   = false;
    const auto through            = renderer.RenderToImage(scene, camera, {128, 128});
    CheckPixel(through, 64, 32, true);
    CheckPixel(through, 64, 112, true);
    CheckPixel(through, 70, 38, false);
    CheckPixel(through, 85, 88, true);
    CheckPixel(through, 48, 48, true);
}

/**
 * @brief Compare the reduced studio pipeline to the full shader with neutral scene fog.
 * @param renderer Real offscreen device.
 * @param flat Use face normals instead of interpolating vertex normals.
 * @param through Exercise double-sided transparency and tint alpha.
 */
void CheckStudio(Isolated& renderer, bool flat, bool through) {
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.z_ = 5;
    MeshInspectMaterial clay;
    clay.flat_shaded_   = flat;
    clay.color_         = {.86f, .67f, .48f, .85f};
    clay.transparent_   = through;
    clay.opacity_       = through ? .32f : 1.f;
    auto mesh           = scene.CreateChild<Mesh>(Geometry::Sphere(.9f, 32, 24), clay);
    mesh->rotation_.x_  = .18f;
    const auto compact  = renderer.RenderToImage(scene, camera, {128, 128});
    auto&      material = mesh->GetMaterial();
    material.fog_       = true;
    material.MarkNeedsUpdate();
    const auto full = renderer.RenderToImage(scene, camera, {128, 128});
    for (std::size_t i = 0; i < full.pixels_.size(); ++i) {
        if (std::abs(int(full.pixels_[i]) - int(compact.pixels_[i])) > 2) {
            throw std::runtime_error(
                "Studio overlay mismatch at channel " + std::to_string(i) + " expected " +
                std::to_string(full.pixels_[i]) + " got " + std::to_string(compact.pixels_[i]));
        }
    }
}
}

/**
 * @brief Exercise point and line batches on the selected graphics device.
 * @return Zero if depth and disk coverage match the visible edit cage.
 */
int main() {
    CheckXrayRestore();
    Isolated renderer;
    CheckFixedTriangles(renderer);
    std::cout << renderer.GetDriverName() << std::endl;
    for (bool flat : {false, true}) {
        CheckStudio(renderer, flat, false);
        CheckStudio(renderer, flat, true);
    }
    for (unsigned samples : {1u, 4u}) {
        for (bool perspective : {false, true}) {
            CheckOverlay(renderer, samples, perspective);
        }
    }
    return 0;
}
