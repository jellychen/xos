/**
 * @file draw-range.cc
 * @brief Verify that dynamic source selection keeps native buffer offsets and shadow depth correct.
 */

#include "draw-range.h"
#include "nerion/adapter/frame.h"
#include "nerion/isolated.h"
#include "nerion/renderable/line-2.h"
#include "nerion/renderable/line.h"
#include "nerion/renderable/points.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/lod-history.h"
#include "nerion/scene/material/lambert.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/transforms.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Fail the current backend when a shortened stream renders different pixels.
 * @param condition Expected invariant.
 * @param reason Label of the failing case.
 */
void Require(bool condition, std::string_view reason) {
    if (!condition) {
        throw std::runtime_error(std::string{reason});
    }
}

/**
 * @brief Create three separated quads with the engine's normal index layout.
 * @param indexed Whether the three quads share vertices within each face.
 * @return One immutable buffer owner for all three quads.
 */
std::shared_ptr<const Geometry> Quads(bool indexed) {
    const auto quad = Geometry::Plane(1, 1);
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (float x : {-2.0f, 0.0f, 2.0f}) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        if (indexed) {
            for (auto index : quad->Indices()) {
                indices.push_back(base + index);
            }
            for (auto vertex : quad->Vertices()) {
                vertex.position_.x_ += x;
                vertices.push_back(vertex);
            }
        } else {
            for (auto index : quad->Indices()) {
                auto vertex = quad->Vertices()[index];
                vertex.position_.x_ += x;
                vertices.push_back(vertex);
            }
        }
    }
    if (indexed) {
        return std::make_shared<const Geometry>(std::move(vertices), std::move(indices));
    }
    return std::make_shared<const Geometry>(std::move(vertices));
}

/**
 * @brief Make the camera look down its negative Z axis at three separated primitives.
 * @return Camera with a pixel-aligned orthographic projection for color comparison.
 */
OrthographicCamera CameraForRanges() {
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 15};
    camera.position_.Set(0, 0, 4);
    return camera;
}

/**
 * @brief Compare an odd, colored triangle across the 16-bit index boundary.
 * @param renderer Device used to render the regular and index-limit buffers.
 * @param camera Common orthographic view of the triangle.
 */
void VerifyMeshIndexWidths(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr PixelSize kSize{48, 32};
    const auto          draw = [&](std::uint32_t last) {
        // In the wide stream the third corner uses 0xffff, which must remain a vertex index.
        std::vector<Vertex> vertices(last + 1);
        vertices[0].position_    = {-1, -1, 0};
        vertices[1].position_    = {1, -1, 0};
        vertices[last].position_ = {0, 1, 0};
        // Nonconstant colors after three indices detect a missing alignment word.
        std::vector<Color> colors(last + 1);
        colors[0]           = {1, 0, 0, 1};
        colors[1]           = {0, 1, 0, 1};
        colors[last]        = {0, 0, 1, 1};
        const auto geometry = std::make_shared<Geometry>(
            std::move(vertices),
            std::vector<std::uint32_t>{0, 1, last},
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors));
        Scene scene;
        scene.Add(std::make_shared<Mesh>(geometry, MeshBasicMaterial{}));
        return renderer.RenderToImage(SceneView{scene, camera}, kSize);
    };
    const auto     narrow  = draw(2);
    const auto     wide    = draw(std::numeric_limits<std::uint16_t>::max());
    constexpr auto kCenter = 4 * (kSize.width_ * (kSize.height_ / 2) + kSize.width_ / 2);
    Require(
        narrow.pixels_[kCenter] > 0 && narrow.pixels_[kCenter + 2] > 0 &&
            narrow.pixels_ == wide.pixels_,
        "Mesh index width changed a vertex color or treated index 65535 as restart");
}

/**
 * @brief Count the point vertices this scene's normal recording passes to a native device.
 * @param scene Authored scene after updating visibility or morph weights.
 * @param camera Receiving camera.
 * @param size Physical size of a standalone View at pixel ratio one.
 * @return Source points represented by the recorded visible intervals.
 */
std::size_t RecordedPoints(const Scene& scene, const Camera& camera, PixelSize size) {
    Detail::Frame frame;
    Detail::SceneLighting lighting;
    std::unique_ptr<Detail::ShadowPlan> shadows;
    Detail::LodHistory lods;
    lods.Begin(scene, camera);
    static_cast<void>(Detail::AppendSceneDraws(
        scene, camera, float(size.width_) / size.height_, {1, 1, 0, 0},
        size, size, false, 1, float(size.height_), frame.draws_, frame.raster_materials_,
        lighting, shadows, {}, lods));
    std::size_t result = 0;
    for (const auto& draw : frame.draws_) {
        if (draw.geometry_->Topology() == PrimitiveTopology::POINTS) {
            draw.ForEachVisibleInstanceRange([&](std::uint32_t, std::uint32_t count) {
                result += count;
            });
        }
    }
    return result;
}

/**
 * @brief Compare multi-range point draws against the same full stream on a native device.
 * @param renderer Device that renders both the culled and unculled snapshots.
 * @param camera Common orthographic camera with a visible window from -3 to 3 on X.
 */
void VerifyPointCulling(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr PixelSize kSize{96, 64};
    constexpr auto kPage = Geometry::kPointBoundsPageSize;
    constexpr std::uint32_t kFirst = kPage + 9, kCount = 5 * kPage + 11;
    std::vector<PointVertex> vertices(7 * kPage + 17, {{80, 0, 0}, {1, 1, 1, 1}});
    // Nonconsecutive visible pages overlap at equal depth. An incorrect traversal changes the
    // order of translucent colors. The third page contributes only at the edge of the camera.
    vertices[kPage + 12] = {{0, 0, 0}, {1, 0, 0, 1}};
    vertices[4 * kPage + 19] = {{0, 0, 0}, {0, 0, 1, 1}};
    vertices[6 * kPage + 16] = {{3.065f, 0.5f, 0}, {1, 0, 0, 1}};
    std::vector<Vec2> uvs(vertices.size(), {0.25f, 0.5f});
    uvs[4 * kPage + 19] = {0.75f, 0.5f};
    std::vector<MorphTarget> morphs(2);
    morphs[0].colors_.resize(vertices.size(), {0, 0, 0, 0});
    morphs[0].colors_[kPage + 12] = {-1, 1, 0, 0};
    morphs[1].positions_.resize(vertices.size());
    morphs[1].positions_[2 * kPage + 41] = {-81, 0, 0};
    const auto geometry = std::make_shared<const Geometry>(
        std::move(vertices), std::move(uvs), std::move(morphs));
    geometry->SetDrawRange(kFirst, kCount);
    auto points = std::make_shared<Points>(geometry);
    points->material_.size_ = 12;
    points->material_.opacity_ = 0.55f;
    points->material_.depth_write_ = false;
    points->material_.vertex_colors_ = true;
    points->material_.force_quads_ = true;
    points->material_.map_ = std::make_shared<const Texture>(
        Image{{2, 1}, {192, 255, 255, 255, 255, 255, 128, 255}},
        TextureColorSpace::LINEAR);
    points->SetMorphWeight(0, 1);
    Scene scene;
    scene.Add(points);
    SceneView view{scene, camera};

    // Only the suffix of page one, all of page four and the prefix of page six survive.
    Require(RecordedPoints(scene, camera, kSize) == 2 * kPage + 11,
            "Point culling did not intersect the three surviving pages with the authored range");
    const auto clipped = renderer.RenderToImage(view, kSize);
    const auto center = 4 * (32 * kSize.width_ + 48);
    const auto edge = 4 * (24 * kSize.width_ + 95);
    Require(clipped.pixels_[center + 1] > 0 && clipped.pixels_[center + 2] > 0 &&
            clipped.pixels_[edge] > 0, "Culling lost blended points or the overscanned edge");
    points->frustum_culled_ = false;
    Require(renderer.RenderToImage(view, kSize).pixels_ == clipped.pixels_,
            "Culling changed point blending, authored UVs or color-morph addressing");
    // At a sample tie the backend's own edge convention must survive culling as well.
    points->position_.y_ = 0.03125f;
    const auto tied = renderer.RenderToImage(view, kSize);
    points->frustum_culled_ = true;
    Require(renderer.RenderToImage(view, kSize).pixels_ == tied.pixels_,
            "Culling changed coverage at an exact pixel boundary");
    points->position_.y_ = 0;
    points->SetMorphWeight(1, 1);
    Require(RecordedPoints(scene, camera, kSize) == kCount,
            "Position morphs must preserve the conservative draw interval");
    const auto morphed = renderer.RenderToImage(view, kSize);
    Require(morphed.pixels_ != clipped.pixels_, "The point morph did not bring a hidden point on screen");
    points->frustum_culled_ = false;
    Require(renderer.RenderToImage(view, kSize).pixels_ == morphed.pixels_,
            "Culling changed a position-morphed cloud");

    // View-space attenuation expands this center into the visible window even though X projects
    // past the right edge. The reduced raster uses its own effective pixel diameter.
    const auto edgeGeometry = std::make_shared<const Geometry>(
        std::vector<PointVertex>{{{6.15f, 0, 0}, {1, 0, 0, 1}}});
    const auto edgeCloud = std::make_shared<Points>(edgeGeometry);
    edgeCloud->material_.size_ = 4;
    PerspectiveCamera perspective{90};
    perspective.position_.z_ = 4;
    Scene perspectiveScene;
    perspectiveScene.Add(edgeCloud);
    SceneView perspectiveView{perspectiveScene, perspective};
    const auto attenuated = renderer.RenderToImage(perspectiveView, kSize);
    Require(attenuated.pixels_[4 * (32 * kSize.width_ + 95)] > 0,
            "Perspective attenuation must keep an offscreen center whose sprite overlaps the View");
    perspectiveScene.SetRenderPixelated(RenderPixelatedOptions{.pixel_size_ = 7});
    const auto reduced = renderer.RenderToImage(perspectiveView, kSize);
    edgeCloud->frustum_culled_ = false;
    Require(renderer.RenderToImage(perspectiveView, kSize).pixels_ == reduced.pixels_,
            "Point culling changed the pixelated perspective raster");
}

/**
 * @brief Verify selected ranges against a physically shortened morph stream.
 * @param renderer Native device serving both reference and tested modes.
 * @param camera Common camera for the ranged geometry and its reference.
 */
void VerifyPointRanges(Isolated& renderer, const OrthographicCamera& camera) {
    // Distinct deltas catch a base-instance offset being applied to just one attribute.
    const std::vector<PointVertex> vertices{
        {{-2.1875f, -0.03125f, 0}, {1, 0, 0, 1}},
        {{ 0.0625f, -0.03125f, 0}, {0, 0, 1, 1}},
        {{ 2.1875f, -0.03125f, 0}, {0, 1, 0, 1}}};
    MorphTarget morph;
    morph.positions_ = {{0, -0.5f, 0}, {0, 0.25f, 0}, {0, 0.5f, 0}};
    morph.colors_    = {{-1, 1, 0, 0}, {1, 0, -1, 0}, {0, -1, 1, 0}};
    MorphTarget selected;
    selected.positions_ = {morph.positions_[1]};
    selected.colors_    = {morph.colors_[1]};
    const auto geometry = std::make_shared<const Geometry>(
        std::vector{vertices}, std::vector<Vec2>{}, std::vector<MorphTarget>{morph});
    const auto expected = std::make_shared<const Geometry>(
        std::vector{vertices[1]}, std::vector<Vec2>{}, std::vector<MorphTarget>{selected});
    geometry->SetDrawRange(1, 1);
    Scene scene;
    Scene reference;
    const auto cloud = std::make_shared<Points>(geometry);
    const auto single = std::make_shared<Points>(expected);
    scene.Add(cloud);
    reference.Add(single);
    for (auto* points : {cloud.get(), single.get()}) {
        points->SetMorphWeight(0, 1);
        points->material_.vertex_colors_ = true;
        points->material_.size_attenuation_ = false;
    }
    for (float size : {1, 9}) {
        cloud->material_.size_ = single->material_.size_ = size;
        const auto actual = renderer.RenderToImage(SceneView{scene, camera}, {96, 64});
        const auto baseline = renderer.RenderToImage(SceneView{reference, camera}, {96, 64});
        Require(actual.pixels_ == baseline.pixels_, "Draw range changed point morph addressing");
        // Every background pixel has zero red. Only the selected, morphed point is red.
        std::size_t colored = 0;
        for (std::size_t i = 0; i < actual.pixels_.size(); i += 4) {
            colored += actual.pixels_[i] == 255;
        }
        Require(colored != 0, "Selected point had no color coverage");
    }
}

/**
 * @brief Compare native point coverage to forced sprite quads at fractional pixel positions.
 * @param renderer Device used for both topology choices.
 * @param camera Orthographic projection with sixteen pixels per world unit.
 */
void VerifyNativePointCoverage(Isolated& renderer, const OrthographicCamera& camera) {
    const std::vector<PointVertex> centers{
        {{-2.0f,  0.0f,       0}, {1, 0, 0, 1}},
        {{-0.5f, -0.015625f,  0}, {0, 1, 0, 1}},
        {{ 0.53125f, 0.03125f, 0}, {0, 0, 1, 1}},
        {{ 2.046875f, 0.046875f, 0}, {1, 1, 0, 1}}};
    const auto geometry = std::make_shared<const Geometry>(std::vector{centers});
    auto cloud = std::make_shared<Points>(geometry);
    cloud->material_.vertex_colors_ = true;
    Scene scene;
    scene.Add(cloud);
    const SceneView view{scene, camera};
    for (float size : {4.0f, 5.0f, 5.5f, 32.0f}) {
        cloud->material_.size_ = size;
        cloud->material_.force_quads_ = false;
        const auto automatic = renderer.RenderToImage(view, {96, 64});
        cloud->material_.force_quads_ = true;
        const auto quads = renderer.RenderToImage(view, {96, 64});
        Require(automatic.pixels_ == quads.pixels_,
                "Native point coverage differs from sprite quads at size " + std::to_string(size));
    }
    // Preserve fragments from an off-screen center whose square overlaps the View.
    cloud->position_.x_ = 1.09375f;
    cloud->material_.size_ = 12;
    cloud->material_.force_quads_ = false;
    const auto border = renderer.RenderToImage(view, {96, 64});
    cloud->material_.force_quads_ = true;
    Require(border.pixels_ == renderer.RenderToImage(view, {96, 64}).pixels_,
            "Native point selection clipped a square touching the View boundary");

    // Exercise sprite-local coordinates and the green-channel cutoff with distinct texels.
    const TextureSampling nearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    auto& material = cloud->material_;
    material.map_ = std::make_shared<const Texture>(
        Image{{2, 2}, {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255}},
        TextureColorSpace::LINEAR, nearest);
    material.alpha_map_ = std::make_shared<const Texture>(
        Image{{2, 2}, {255, 255, 255, 255, 255, 0, 255, 255,
                       255, 127, 255, 255, 255, 255, 255, 255}},
        TextureColorSpace::LINEAR, nearest);
    material.alpha_test_ = 0.25f;
    material.opacity_ = 0.75f;
    material.size_ = 9;
    material.vertex_colors_ = false;
    cloud->position_.x_ = 0;
    material.force_quads_ = false;
    const auto mapped = renderer.RenderToImage(view, {96, 64});
    material.force_quads_ = true;
    Require(mapped.pixels_ == renderer.RenderToImage(view, {96, 64}).pixels_,
            "Native point sprite UV or alpha cutoff differs from the quad path");
}

/**
 * @brief Compare selected native strip and loop ranges against shortened vertex streams.
 * @param renderer Device used to compare whole-buffer and physically shortened paths.
 * @param camera Common orthographic camera.
 */
void VerifyNativeLineRanges(Isolated& renderer, const OrthographicCamera& camera) {
    const std::vector<Vertex> vertices{
        {{-2.5f, -1.0f, 0}}, {{-1.0f, 0.09375f, 0}},
        {{ 1.0f, 0.09375f, 0}}, {{2.5f, 1.0f, 0}}};
    const auto geometry = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_STRIP, std::vector{vertices});
    const auto shortLine = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_STRIP, std::vector{vertices[1], vertices[2]});
    geometry->SetDrawRange(1, 2);
    Scene lineScene;
    Scene lineReference;
    lineScene.Add(std::make_shared<Line>(geometry));
    lineReference.Add(std::make_shared<Line>(shortLine));
    Require(renderer.RenderToImage(SceneView{lineScene, camera}, {96, 64}).pixels_ ==
            renderer.RenderToImage(SceneView{lineReference, camera}, {96, 64}).pixels_,
            "Native line strip did not start at the selected vertex");

    const auto loop = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_LOOP, std::vector{vertices});
    const auto shortLoop = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_LOOP, std::vector{vertices[1], vertices[2], vertices[3]});
    loop->SetDrawRange(1, 3);
    Scene loopScene;
    Scene loopReference;
    loopScene.Add(std::make_shared<Line>(loop));
    loopReference.Add(std::make_shared<Line>(shortLoop));
    Require(renderer.RenderToImage(SceneView{loopScene, camera}, {96, 64}).pixels_ ==
            renderer.RenderToImage(SceneView{loopReference, camera}, {96, 64}).pixels_,
            "Native line loop did not close across the selected endpoints");
}

/**
 * @brief Check that culling wide strokes retains only the requested source interval.
 * @param renderer Native device that will draw both the shared and shortened stroke.
 * @param camera Common orthographic camera.
 */
void VerifyWideLineRanges(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr auto kPage = Geometry::kWideLineBoundsPageSize;
    const LineSegment hidden{{-75, 1, 0}, {-70, 1, 0}};
    const LineSegment visible{{-1.5f, 0.3f, 0}, {1.5f, 0.3f, 0}};
    std::vector<LineSegment> strokes(3 * kPage, hidden);
    strokes[kPage + 1] = visible;
    // A visible excluded sibling forces clipping at the end of the selected page.
    strokes[kPage + 2] = {{-1.5f, -0.7f, 0}, {1.5f, -0.7f, 0}};
    const auto wide = std::make_shared<const Geometry>(std::move(strokes));
    wide->SetDrawRange(kPage - 1, 3);
    Scene wideScene;
    Scene wideReference;
    LineMaterial style;
    style.width_ = 2.5f;
    const auto lines = std::make_shared<Line2>(wide, style);
    wideScene.Add(lines);
    wideReference.Add(std::make_shared<Line2>(
        std::make_shared<const Geometry>(std::vector{visible}), style));
    const auto expected = renderer.RenderToImage(SceneView{wideReference, camera}, {96, 64});
    for (bool cull : {false, true}) {
        lines->frustum_culled_ = cull;
        Require(renderer.RenderToImage(SceneView{wideScene, camera}, {96, 64}).pixels_ ==
                expected.pixels_, "Wide line culling changed the selected interval");
    }
}

/**
 * @brief Verify that the native shadow pass uses the same indexed source range as the camera.
 * @param renderer Device providing the shadow atlas and lighting.
 * @param camera Orthographic receiver camera.
 */
void VerifyShadowRange(Isolated& renderer, const OrthographicCamera& camera) {
    const auto geometry = Quads(true);
    MeshBasicMaterial depthOnly;
    depthOnly.color_write_ = false;
    depthOnly.depth_test_  = false;
    const auto caster     = std::make_shared<Mesh>(geometry, depthOnly);
    const auto single     = std::make_shared<Mesh>(Geometry::Plane(), depthOnly);
    const auto receiver   = std::make_shared<Mesh>(Geometry::Plane(6, 4), MeshLambertMaterial{});
    auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 1.8f);
    light->position_.Set(0, 0, 4);
    light->cast_shadow_ = true;
    caster->cast_shadow_ = single->cast_shadow_ = true;
    caster->position_.z_ = single->position_.z_ = 0.6f;
    receiver->receive_shadow_ = true;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.Add(receiver);
    scene.Add(light);
    scene.Add(caster);
    const auto full = renderer.RenderToImage(SceneView{scene, camera}, {96, 64});
    geometry->SetDrawRange(6, 6);
    const auto ranged = renderer.RenderToImage(SceneView{scene, camera}, {96, 64});
    scene.Remove(*caster);
    scene.Add(single);
    const auto reference = renderer.RenderToImage(SceneView{scene, camera}, {96, 64});
    Require(full.pixels_ != ranged.pixels_ && ranged.pixels_ == reference.pixels_,
            "Shadow range differs from a mesh containing only the selected triangles");
}

}  // namespace

/**
 * @brief Check the point and native line draw ranges independently of other raster primitives.
 * @param renderer Native backend under test.
 */
void VerifyNativePrimitiveRanges(Isolated& renderer) {
    const auto camera = CameraForRanges();
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    VerifyPointRanges(renderer, camera);
    VerifyNativePointCoverage(renderer, camera);
    VerifyPointCulling(renderer, camera);
    VerifyNativeLineRanges(renderer, camera);
    std::cout << "Point visibility, Morph ranges, clipped strips and loop closure passed\n";
}

/**
 * @brief Check changing ranges and compare indexed and sequential geometry against a short mesh.
 * @param renderer Native device to validate.
 * @return Center, right, empty and restored frames in comparison order.
 */
Image VerifyDrawRanges(Isolated& renderer) {
    constexpr PixelSize kSize{96, 64};
    const auto camera = CameraForRanges();
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});

    const auto indexed = Quads(true);
    const auto sequential = Quads(false);
    MeshBasicMaterial material{{1, 0, 0, 1}};
    const auto mesh = std::make_shared<Mesh>(indexed, material);
    const auto unindexed = std::make_shared<Mesh>(sequential, material);
    unindexed->visible_ = false;
    Scene scene;
    scene.Add(mesh);
    scene.Add(unindexed);
    const SceneView view{scene, camera};
    Scene reference;
    const auto quad = std::make_shared<Mesh>(Geometry::Plane(), material);
    reference.Add(quad);
    const SceneView referenceView{reference, camera};

    // Cover a nonzero index offset, nonzero vertex offset, zero count, and range reset.
    Image sheet{{kSize.width_, kSize.height_ * 4}, {}};
    indexed->SetDrawRange(6, 6);
    const auto center = renderer.RenderToImage(view, kSize);
    Require(center.pixels_ == renderer.RenderToImage(referenceView, kSize).pixels_,
            "Indexed range did not select the center quad");
    mesh->material_.wireframe_ = quad->material_.wireframe_ = true;
    const auto wireframe = renderer.RenderToImage(view, kSize);
    Require(wireframe.pixels_ != center.pixels_ &&
            wireframe.pixels_ == renderer.RenderToImage(referenceView, kSize).pixels_,
            "Wireframe range did not select the center quad's expanded indices");
    mesh->material_.wireframe_ = quad->material_.wireframe_ = false;
    mesh->visible_       = false;
    unindexed->visible_  = true;
    quad->position_.x_   = 2;
    sequential->SetDrawRange(12, DrawRange::all_);
    const auto right = renderer.RenderToImage(view, kSize);
    Require(right.pixels_ != center.pixels_ &&
            right.pixels_ == renderer.RenderToImage(referenceView, kSize).pixels_,
            "Sequential range did not clamp at the end of the vertex stream");
    sequential->SetDrawRange(DrawRange::all_);
    const auto empty = renderer.RenderToImage(view, kSize);
    Require(sequential->GetDrawRange().count_ == 0 && empty.pixels_ != right.pixels_,
            "An out-of-bounds draw range produced fragments");
    mesh->visible_ = true;
    unindexed->visible_ = false;
    indexed->SetDrawRange(0);
    const auto full = renderer.RenderToImage(view, kSize);
    Require(full.pixels_ != center.pixels_, "Resetting the draw range did not restore geometry");
    for (const auto* image : {&center, &right, &empty, &full}) {
        sheet.pixels_.insert(sheet.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    VerifyMeshIndexWidths(renderer, camera);
    VerifyPointRanges(renderer, camera);
    VerifyNativePointCoverage(renderer, camera);
    VerifyPointCulling(renderer, camera);
    VerifyNativeLineRanges(renderer, camera);
    VerifyWideLineRanges(renderer, camera);
    VerifyShadowRange(renderer, camera);
    std::cout << "Mesh, wireframe, point morph, line and shadow draw ranges passed\n";
    return sheet;
}

/**
 * @brief Compare warmed frames with one million points authored and 1024 selected.
 * @param renderer Device used for alternating timings and the correctness comparison.
 */
void BenchmarkDrawRange(Isolated& renderer) {
    constexpr PixelSize kSize{768, 512};
    constexpr std::uint32_t kCount = 1'000'000;
    constexpr std::uint32_t kSelected = 1024;
    constexpr std::uint32_t kFirst = kCount - kSelected;
    std::vector<PointVertex> points;
    points.reserve(kCount);
    // The inactive prefix is visible in a full render so the benchmark measures work actually
    // removed by the range. Offset and color of the suffix differ from those of the prefix.
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const auto color = i < kFirst ? Color{1, 0, 0, 1} : Color{0, 1, 0, 1};
        points.push_back({{float(i % 752) + 8.5f, float((i * 53) % 496) + 8.5f, 0}, color});
    }
    const auto reference = std::make_shared<const Geometry>(
        std::vector<PointVertex>(points.begin() + kFirst, points.end()));
    const auto geometry = std::make_shared<const Geometry>(std::move(points));
    PointsMaterial style;
    style.size_ = 4;
    style.size_attenuation_ = false;
    style.vertex_colors_ = true;
    auto cloud = std::make_shared<Points>(geometry, style);
    Scene scene;
    Scene shortened;
    scene.Add(cloud);
    shortened.Add(std::make_shared<Points>(reference, style));
    OrthographicCamera camera{0, 768, 512, 0, 0.1f, 15};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    const SceneView baseline{shortened, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});

    const auto full = renderer.RenderToImage(view, kSize);
    cloud->material_.force_quads_ = true;
    Require(full.pixels_ == renderer.RenderToImage(view, kSize).pixels_,
            "Million-point native draw differs from the original quad path");
    cloud->material_.force_quads_ = false;
    geometry->SetDrawRange(kFirst, kSelected);
    const auto selected = renderer.RenderToImage(view, kSize);
    Require(full.pixels_ != selected.pixels_ &&
            selected.pixels_ == renderer.RenderToImage(baseline, kSize).pixels_,
            "Selected point interval differs from the physically shortened stream");
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t kSamples = 16;
    std::array<std::array<double, kSamples>, 3> times{};
    // Interleave both paths after upload and force the same frame-completion boundary.
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
        for (std::size_t lane = 0; lane < times.size(); ++lane) {
            cloud->material_.force_quads_ = lane == 0;
            geometry->SetDrawRange(lane < 2 ? 0 : kFirst, lane < 2 ? kCount : kSelected);
            const auto begin = Clock::now();
            static_cast<void>(renderer.RenderToImage(view, kSize));
            times[lane][sample] =
                std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        }
    }
    for (auto& lane : times) {
        std::ranges::sort(lane);
    }
    std::cout << "Draw range point cloud at 768x512, render + readback p50 "
              << times[0][kSamples / 2] << " ms for 1000000 forced quads, "
              << times[1][kSamples / 2] << " ms for 1000000 automatic, "
              << times[2][kSamples / 2] << " ms for 1024 selected from the same buffer\n";
}

/**
 * @brief Measure a million-point stream when exactly one page intersects the receiving raster.
 * @param renderer Native renderer used without modifying its point mode.
 * @return Linear sparse frame for comparison with Three.js.
 */
Image BenchmarkPointCulling(Isolated& renderer) {
    constexpr PixelSize kSize{768, 512};
    constexpr std::uint32_t kCount = 1'000'000;
    constexpr auto kPage = Geometry::kPointBoundsPageSize;
    constexpr auto kFirst = 488 * kPage;
    std::vector<PointVertex> points;
    points.reserve(kCount);
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const bool onScreen = i >= kFirst && i < kFirst + kPage;
        // Compare APIs away from the exact half-pixel tie between native points and quads.
        const float x = float(i % 752) + 8.25f + (onScreen ? 0 : 1536);
        const float y = float((i * 53) % 496) + 8.25f;
        const auto color = onScreen ? Color{0, 1, 0, 1} : Color{1, 0, 0, 1};
        points.push_back({{x, y, 0}, color});
    }
    const auto geometry = std::make_shared<const Geometry>(std::move(points));
    PointsMaterial style;
    style.size_ = 4;
    style.size_attenuation_ = false;
    style.vertex_colors_ = true;
    auto cloud = std::make_shared<Points>(geometry, style);
    Scene scene;
    scene.Add(cloud);
    OrthographicCamera camera{0, 768, 512, 0, 0.1f, 15};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});

    cloud->frustum_culled_ = false;
    auto baseline = renderer.RenderToImage(view, kSize);
    cloud->frustum_culled_ = true;
    Require(RecordedPoints(scene, camera, kSize) == kPage,
            "Point culling must reduce the million-point stream to the one visible page");
    Require(baseline.pixels_ == renderer.RenderToImage(view, kSize).pixels_,
            "Automatic point culling changed the million-point image");

    using Clock = std::chrono::steady_clock;
    constexpr std::size_t kSamples = 16;
    std::array<std::array<double, kSamples>, 2> times{};
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
        for (std::size_t lane = 0; lane < times.size(); ++lane) {
            cloud->frustum_culled_ = lane != 0;
            const auto begin = Clock::now();
            static_cast<void>(renderer.RenderToImage(view, kSize));
            times[lane][sample] =
                std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        }
    }
    for (auto& lane : times) {
        std::ranges::sort(lane);
    }
    std::cout << "Sparse million-point cloud at 768x512, render + readback p50 "
              << times[0][kSamples / 2] << " ms for 1000000 submitted, "
              << times[1][kSamples / 2] << " ms for " << kPage << " submitted after culling\n";
    return baseline;
}

}  // namespace XOS::Nerion::test
