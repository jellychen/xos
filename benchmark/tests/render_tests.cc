/**
 * @file render_tests.cc
 * @brief Verifies scene ownership, depth, clipping, and filtered view pixels.
 */

#include "nerion/isolated.h"
#include "nerion/postprocess/color-lut.h"
#include "nerion/postprocess/fullscreen-shader.h"
#include "nerion/renderable/points.h"
#include "nerion/renderable/line.h"
#include "nerion/renderable/line-2.h"
#include "nerion/renderable/reflector.h"
#include "nerion/compositor/compositor.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/cube-texture.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/scene-bounds.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/material/normal.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/light/point.h"
#include "nerion/scene/light/spot.h"
#include "nerion/scene/light/sun.h"
#include "nerion/scene/group.h"
#include "nerion/scene/lod.h"
#include "nerion/asset/gltf/gltf-loader.h"
#include "nerion/asset/fbx/fbx-loader.h"
#include "nerion/asset/model/loader.h"
#include "../../components/nerion/adapter/compact-raster-instance.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/shadow-indices.h"
#include "../../components/nerion/asset/gaussian/gaussian-splat-loader.h"
#include "../../components/nerion/renderable/gaussian-depth-order.h"
#include "../../components/nerion/renderable/gaussian-projection-cache.h"
#include "../../components/nerion/utils/write-png.h"
#include "nerion/asset/obj/obj-loader.h"
#include "nerion/animation/mixer.h"
#include "benchmark/samples/desktop/dragon-gallery.h"
#include "benchmark/samples/desktop/dragon-scene.h"
#include "../samples/desktop/fatline-spatial.h"
#include "../samples/desktop/wide-line-workload.h"
#include "nerion/renderable/instanced-mesh.h"
#include "draco-fixture.h"
#include "mesh-instance-bench.h"
#include "draw-range.h"
#include "morph-culling.h"
#include "emissive-volume-fixture.h"
#include "normal-tangent-fixture.h"
#include "material-variants-fixture.h"
#include "animation-blend-fixture.h"
#include "world-line-benchmark.h"
#include "glass-benchmark.h"
#include "material-light-room.h"
#include "official-frame-sequence.h"
#include "official-buffer-geometry.h"
#include "official-cube.h"
#include "official-texture-scenes.h"
#include "official-afterimage.h"
#include "official-instancing-dynamic.h"
#include "official-instancing-morph.h"
#include "official-instancing-performance.h"
#include "official-rect-area.h"
#include "official-camera-array.h"
#include "official-helpers.h"
#include "official-morph.h"
#include "official-transmission.h"
#include "official-gltf-lamp.h"
#include "official-gltf-instancing.h"
#include "official-horse.h"
#include "official-obj.h"
#include "official-gltf-room.h"
#include "object-outline-fixture.h"
#include "official-soldier.h"
#include "batch-guide-fixture.h"
#include "scene-helpers-fixture.h"
#include "rect-area-fixture.h"
#include "cube-camera-fixture.h"
#include "dense-world-visibility.h"
#include "indirect-history-fixture.h"
#include "reflection-history-fixture.h"
#include "skin-state-fixture.h"
#include "asset-lifetime-fixture.h"
#include "avif-fixture.h"
#include "webp-fixture.h"
#include "benchmark/samples/desktop/frosted-glass-scene.h"
#include "benchmark/samples/desktop/indirect-light-scene.h"
#include "benchmark/samples/desktop/morph-showcase.h"
#include "benchmark/samples/desktop/model-camera.h"
#include "common/files/temporary-directory.h"
#include "fxaa-scene.h"
#include "lit-scenes.h"
#include "../../components/nerion/renderable/sprite.h"
#include "../../components/nerion/scene/scene-bounds.h"
#include "shader-pass-fixture.h"
#include "shader-pass-fixture-spirv.h"
#include "tone-mapping-fixture.h"
#include "tone-mapping-fixture-spirv.h"
#if defined(NXR_HAS_SKIA)
#include "benchmark/samples/desktop/samba-showcase.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#endif

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {

/**
 * @brief RGBA channels expanded to integers for tolerant pixel comparison.
 */
using Pixel = std::array<int, 4>;

/**
 * @brief Read one pixel from the renderer's top-down RGBA8 output.
 * @param image Image resource accessed by the operation.
 * @param x Horizontal pixel coordinate.
 * @param y Vertical pixel coordinate.
 * @return The pixel channels at the requested coordinates.
 */
Pixel ReadPixel(const XOS::Nerion::Image& image, int x, int y) {
    // Byte index for the requested top-left pixel coordinate.
    const auto offset = (static_cast<std::size_t>(y) * image.size_.width_ + x) * 4;
    return {
        image.pixels_[offset],
        image.pixels_[offset + 1],
        image.pixels_[offset + 2],
        image.pixels_[offset + 3]};
}

/**
 * @brief Fail the current smoke test with a diagnostic message.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 * @param value Source value used by the conversion or output written by the reader.
 */
void Expect(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Compare all four channels with allowance for backend rounding differences.
 * @param image Image resource accessed by the operation.
 * @param expected Expected error, value or state.
 * @param x Horizontal pixel coordinate.
 * @param y Vertical pixel coordinate.
 * @param tolerance Maximum permitted numeric difference in the comparison.
 */
void ExpectPixel(const XOS::Nerion::Image& image, int x, int y, Pixel expected, int tolerance = 2) {
    // GPU result used for all channel comparisons.
    const auto actual = ReadPixel(image, x, y);
    for (std::size_t channel = 0; channel < expected.size(); ++channel) {
        if (std::abs(actual[channel] - expected[channel]) > tolerance) {
            throw std::runtime_error(
                "Unexpected pixel at " + std::to_string(x) + ", " + std::to_string(y) +
                " channel " + std::to_string(channel) + ": expected " +
                std::to_string(expected[channel]) + ", got " + std::to_string(actual[channel]));
        }
    }
}

/**
 * @brief Verify PNG memory decoding, JPEG file loading, and failure on damaged input.
 */
void TestTextureDecoding() {
    // Encoded fixture directory resolved at build time for direct and xmake test launches.
    const std::filesystem::path fixtures{NXR_TEXTURE_FIXTURES};
    // In a GLB the PNG byte span comes from a buffer view rather than a distinct file.
    std::ifstream pngFile{fixtures / "texture-rgba.png", std::ios::binary};
    Expect(pngFile.is_open(), "Opening the PNG fixture failed");
    const std::vector<std::uint8_t> pngBytes{
        std::istreambuf_iterator<char>{pngFile}, std::istreambuf_iterator<char>{}};
    const auto png = XOS::Nerion::Texture::FromEncoded(pngBytes);
    Expect(
        png->ColorSpace() == XOS::Nerion::TextureColorSpace::SRGB, "Color images should default to sRGB");
    Expect(
        png->GetImage().size_.width_ == 2 && png->GetImage().size_.height_ == 2,
        "Unexpected PNG extent");
    ExpectPixel(png->GetImage(), 0, 0, {128, 64, 255, 128}, 0);
    ExpectPixel(png->GetImage(), 0, 1, {201, 95, 10, 255}, 0);
    ExpectPixel(png->GetImage(), 1, 1, {99, 33, 77, 0}, 0);

    // An RGB JPEG expands to opaque RGBA while honoring the supplied texture encoding.
    const auto jpeg =
        XOS::Nerion::Texture::Load(fixtures / "texture-rgb.jpg", XOS::Nerion::TextureColorSpace::LINEAR);
    Expect(jpeg->ColorSpace() == XOS::Nerion::TextureColorSpace::LINEAR, "JPEG encoding override was lost");
    Expect(
        jpeg->GetImage().size_.width_ == 2 && jpeg->GetImage().size_.height_ == 2,
        "Unexpected JPEG extent");
    ExpectPixel(jpeg->GetImage(), 1, 1, {121, 95, 63, 255});

    // The PNG magic bytes alone must fail without publishing a partially decoded texture.
    bool damagedImageRejected = false;
    try {
        static_cast<void>(XOS::Nerion::Texture::FromEncoded(std::span{pngBytes}.first(8)));
    } catch (const std::runtime_error&) {
        damagedImageRejected = true;
    }
    Expect(damagedImageRejected, "A truncated PNG must be rejected");
}

/**
 * @brief Verify closed torus-knot seams, independent UV endpoints and bounded indexed storage.
 */
void TestTorusKnotGeometry() {
    using XOS::Nerion::Geometry;
    // The default winding pair closes along the tube and around its circular cross section.
    constexpr unsigned kRings = 40;
    constexpr unsigned kSides = 12;
    const auto mesh = Geometry::TorusKnot(1.5f, 0.5f, kRings, kSides);
    const auto vertices = mesh->Vertices();
    Expect(vertices.size() == (kRings + 1) * (kSides + 1) &&
               mesh->Indices().size() == kRings * kSides * 6,
           "Torus knot tessellation dropped an indexed ring");
    const auto& start = vertices.front();
    const auto& end = vertices.back();
    Expect(start.position_.x_ == end.position_.x_ &&
               start.position_.y_ == end.position_.y_ &&
               start.position_.z_ == end.position_.z_ &&
               start.normal_.x_ == end.normal_.x_ &&
               start.normal_.y_ == end.normal_.y_ &&
               start.normal_.z_ == end.normal_.z_ &&
               start.uv_.x_ == 0 && start.uv_.y_ == 1 && end.uv_.x_ == 1 && end.uv_.y_ == 0,
           "Torus knot lost the matching normals or independent texture seams");

    // Unrepresentable input must fail before allocating a partial indexed mesh.
    bool oversizedRejected = false;
    try {
        static_cast<void>(Geometry::TorusKnot(
            1, 0.4f, std::numeric_limits<unsigned>::max(), kSides));
    } catch (const std::length_error&) {
        oversizedRejected = true;
    }
    Expect(oversizedRejected, "Torus knot accepted an unrepresentable tessellation");
}

/**
 * @brief Render a quad whose six reordered indices address four shared vertices.
 * @param renderer Device used for the offscreen indexed and non-indexed captures.
 */
void TestIndexedGeometry(XOS::Nerion::Isolated& renderer) {
    // Vertices lie in the XY plane. Their order does not form a non-indexed triangle list.
    const std::vector<XOS::Nerion::Vertex> vertices{
        {{-0.8f, -0.8f, 0}, {0, 1}},
        { {0.8f, -0.8f, 0}, {1, 1}},
        { {-0.8f, 0.8f, 0}, {0, 0}},
        {  {0.8f, 0.8f, 0}, {1, 0}},
    };
    // Two triangles use shared vertices where they meet at the diagonal.
    const std::vector<std::uint32_t> indices{2, 0, 3, 3, 0, 1};
    const auto             geometry = std::make_shared<const XOS::Nerion::Geometry>(vertices, indices);
    XOS::Nerion::PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    renderer.SetClearColor({0, 0, 0, 1});

    // Compare the indexed pixels with the same triangles after expansion to a vertex list.
    std::vector<XOS::Nerion::Vertex> triangles;
    for (const auto index : indices) {
        triangles.push_back(vertices[index]);
    }
    const XOS::Nerion::MeshBasicMaterial material{
        {0.8f, 0.4f, 0.2f, 1},
        XOS::Nerion::Texture::Checkerboard(3, 2)
    };
    XOS::Nerion::Scene indexed;
    indexed.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, material));
    const auto image = renderer.RenderToImage(XOS::Nerion::SceneView{indexed, camera}, {64, 64});
    XOS::Nerion::Scene expanded;
    expanded.Add(std::make_shared<XOS::Nerion::Mesh>(
        std::make_shared<const XOS::Nerion::Geometry>(std::move(triangles)), material));
    const auto expected = renderer.RenderToImage(XOS::Nerion::SceneView{expanded, camera}, {64, 64});
    Expect(image.pixels_ == expected.pixels_, "Indexed and expanded geometry differ");
    ExpectPixel(image, 32, 32, {204, 102, 51, 255});

    // Reject out-of-range indices before any GPU submission can refer to them.
    bool rejected = false;
    try {
        const XOS::Nerion::Geometry invalid{
            vertices, {0, 1, 4}
        };
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected, "Invalid triangle index was accepted");
}

/**
 * @brief Verify OBJ grouping, relative indices, UV origin, MTL, and the concave polygon preview.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestObjLoading(XOS::Nerion::Isolated& renderer) {
    auto asset =
        XOS::Nerion::OBJLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "obj-concave.obj");
    auto* polygon = asset->GetObjectByName("Polygon");
    Expect(polygon && polygon->Children().size() == 1, "OBJ must preserve its named object");
    const auto* mesh = dynamic_cast<const XOS::Nerion::Mesh*>(&*polygon->Children().front());
    Expect(
        mesh && mesh->GetGeometry()->Vertices().size() == 5 &&
            mesh->GetGeometry()->Indices().size() == 9,
        "OBJ concave polygon was not triangulated");
    const auto* material = mesh->material_.Phong();
    Expect(
        material && material->shininess_ == 16 &&
            std::abs(mesh->material_.color_.g_ - 0.603827f) < 1e-6f,
        "OBJ material library was not decoded");
    Expect(mesh->GetGeometry()->Vertices().front().uv_.y_ == 1, "OBJ V origin was not converted");
    const auto colors = mesh->GetGeometry()->Colors();
    Expect(
        colors.size() == 5 && std::abs(colors[0].r_ - 0.214041f) < 1e-6f && colors[1].r_ == 1,
        "OBJ vertex colors did not decode to linear RGB or provide a white default");
    XOS::Nerion::Scene scene;
    scene.Add(std::move(asset));
    scene.Add(std::make_shared<XOS::Nerion::AmbientLight>());
    const XOS::Nerion::PerspectiveCamera camera;
    renderer.SetClearColor({0, 0, 0, 1});
    const auto image = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {96, 96});
    Expect(ReadPixel(image, 48, 62)[1] > 40, "OBJ face did not render with its material");
    ExpectPixel(image, 48, 31, {0, 0, 0, 255});
}

/** @brief Draw the OBJ topology fixtures with one world unit per physical pixel. */
XOS::Nerion::Image DrawObjPrimitives(XOS::Nerion::Isolated& renderer, const std::shared_ptr<XOS::Nerion::Object3D>& root) {
    XOS::Nerion::Scene scene;
    scene.Add(root);
    scene.Add(std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{1, 1, 1, 1}, 1.45f));
    XOS::Nerion::OrthographicCamera camera{0, 128, 96, 0, 0.1f, 16};
    camera.position_.z_ = 4;
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0.035f, 0.055f, 0.085f, 1});
    return renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {128, 96});
}

/** @brief Check absolute and relative indices, topology boundaries and vertex payloads. */
void TestObjMixedPrimitives(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const auto asset =
        ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "obj-mixed.obj");
    const auto* mixed = asset.scene_->GetObjectByName("Mixed");
    const auto* tail  = asset.scene_->GetObjectByName("Tail");
    Expect(
        mixed && mixed->Children().size() == 4 && tail && tail->Children().size() == 1,
        "OBJ mixed group lost a primitive batch or its neighboring group");
    const auto  children = mixed->Children();
    const auto* line     = dynamic_cast<const Line*>(children[1].get());
    const auto* cloud    = dynamic_cast<const Points*>(children[2].get());
    Expect(
        dynamic_cast<const Mesh*>(children[0].get()) && line && cloud &&
            dynamic_cast<const Mesh*>(children[3].get()) &&
            dynamic_cast<const Line*>(tail->Children()[0].get()),
        "OBJ mixed group did not keep drawables in source order");
    const auto&                            geometry = *line->GetGeometry();
    constexpr std::array<std::uint32_t, 6> expected{0, 1, 1, 2, 3, 4};
    Expect(
        geometry.Topology() == PrimitiveTopology::LINE_SEGMENTS &&
            std::ranges::equal(geometry.Indices(), expected) && geometry.Vertices().size() == 5,
        "OBJ adjacency did not share corners or introduced a segment across records");
    Expect(
        geometry.Vertices()[0].uv_.y_ == 0.75f && geometry.Vertices()[2].uv_.x_ == 0.5f &&
            std::abs(geometry.Colors()[0].r_ - 0.132868f) < 1e-6f,
        "OBJ line did not retain its UV origin and linear vertex tint");
    const auto points = cloud->GetGeometry()->PointVertices();
    Expect(
        points.size() == 3 && points[0].position_.x_ == 58.4f && points[1].position_.x_ == 16.3f &&
            points[2].position_.x_ == 34.7f && points[2].color_.r_ == 1 &&
            cloud->material_.size_ == 1 && cloud->material_.vertex_colors_ &&
            !cloud->material_.size_attenuation_,
        "OBJ p records did not batch colored point vertices in reference order");

    const auto image = DrawObjPrimitives(renderer, asset.scene_);
    ExpectPixel(image, 16, 37, {133, 21, 3, 255});
    ExpectPixel(image, 47, 35, {9, 14, 22, 255});

    // Each malformed record must fail in the importer with its source line, even when another
    // valid topology has already filled a batch.
    const auto path =
        std::filesystem::temp_directory_path() /
        ("nxr-obj-invalid-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".obj");
    for (const std::string_view record :
         {"l 1", "l 1/0 2", "l 1/1/1 2", "p 0", "p -3", "p 1/1", "p"}) {
        {
            std::ofstream file(path);
            file << "v 0 0 0\nv 1 0 0\nvt 0 0\np 1\n" << record << '\n';
            Expect(static_cast<bool>(file), "Writing the invalid OBJ fixture failed");
        }
        bool rejected = false;
        try {
            static_cast<void>(OBJLoader{}.Load(path));
        } catch (const std::runtime_error& error) {
            rejected = std::string_view(error.what()).find(":5: OBJ") != std::string_view::npos;
        }
        std::filesystem::remove(path);
        Expect(rejected, "Malformed OBJ point or line did not identify its source line");
    }
}

/** @brief Render the stock OBJLoader line, mapped point and bare-cloud parity fixtures. */
XOS::Nerion::Image CaptureObjPrimitives(XOS::Nerion::Isolated& renderer, const std::filesystem::path& path) {
    using namespace XOS::Nerion;
    const auto asset     = ModelLoader{}.Load(path);
    const bool cloudOnly = path.filename() == "obj-vertex-cloud.obj";
    if (cloudOnly) {
        const auto  children = asset.scene_->Children();
        const auto* points =
            children.size() == 1 ? dynamic_cast<const Points*>(children[0].get()) : nullptr;
        Expect(
            points && points->GetGeometry()->PointVertices().size() == 4 &&
                points->material_.size_ == 1 && points->material_.vertex_colors_,
            "Vertex-only OBJ did not produce the fallback colored point cloud");
    } else {
        const auto* traces  = asset.scene_->GetObjectByName("Traces");
        const auto* markers = asset.scene_->GetObjectByName("Markers");
        Expect(
            traces && traces->Children().size() == 2 && markers && markers->Children().size() == 1,
            "OBJ material boundaries did not split the line and point batches");
        const auto* paths  = dynamic_cast<const Line*>(traces->Children()[0].get());
        const auto* fade   = dynamic_cast<const Line*>(traces->Children()[1].get());
        const auto* points = dynamic_cast<const Points*>(markers->Children()[0].get());
        constexpr std::array<std::uint32_t, 8> expected{0, 1, 1, 2, 3, 4, 4, 5};
        Expect(
            paths && paths->GetGeometry()->Vertices().size() == 6 &&
                std::ranges::equal(paths->GetGeometry()->Indices(), expected) &&
                paths->GetGeometry()->Vertices()[3].uv_.y_ == 0.25f && fade &&
                fade->material_.transparent_ && fade->material_.opacity_ == 0.5f,
            "Textured line references or MTL dissolve were lost when packing segments");
        Expect(
            points && points->GetGeometry()->PointVertices().size() == 4 &&
                points->GetGeometry()->PointUvs().empty() && points->material_.map_ &&
                points->material_.size_ == 10 && points->material_.transparent_ &&
                points->material_.opacity_ == 0.75f,
            "Named OBJ points lost their sprite texture, opacity or default size");
    }

    const auto image = DrawObjPrimitives(renderer, asset.scene_);
    if (cloudOnly) {
        ExpectPixel(image, 18, 22, {255, 5, 8, 255});
        ExpectPixel(image, 17, 22, {9, 14, 22, 255});
    } else {
        ExpectPixel(image, 20, 15, {255, 13, 4, 255});
        ExpectPixel(image, 42, 35, {255, 13, 4, 255});
        ExpectPixel(image, 57, 36, {9, 14, 22, 255});
        ExpectPixel(image, 61, 50, {9, 89, 138, 255});
        ExpectPixel(image, 43, 73, ReadPixel(image, 46, 70));
        Expect(
            ReadPixel(image, 36, 73) != Pixel{9, 14, 22, 255},
            "Mapped point was missing beside the depth-testing blocker");
    }
    std::cout << "OBJ line and point rendering passed\n";
    return image;
}

/** @brief Exercise all OBJ point and line paths in the ordinary native regression. */
void TestObjPrimitiveFixtures(XOS::Nerion::Isolated& renderer) {
    TestObjMixedPrimitives(renderer);
    const std::filesystem::path fixtures{NXR_TEXTURE_FIXTURES};
    static_cast<void>(CaptureObjPrimitives(renderer, fixtures / "obj-primitives.obj"));
    static_cast<void>(CaptureObjPrimitives(renderer, fixtures / "obj-vertex-cloud.obj"));
}

/**
 * @brief Verify an OBJ/MTL material fixture or the textured r187 character and capture it.
 * @param renderer Native device under comparison.
 * @param path Local OBJ with its relative material and image files.
 * @return Top-down linear image rendered with the pinned WebGL comparison camera and lights.
 */
XOS::Nerion::Image CaptureObjMaterials(XOS::Nerion::Isolated& renderer, const std::filesystem::path& path) {
    using namespace XOS::Nerion;
    const bool         cards  = path.filename() == "obj-materials.obj";
    const PixelSize    size   = cards ? PixelSize{288, 192} : PixelSize{384, 384};
    auto               asset  = ModelLoader{}.Load(path);
    OrthographicCamera camera = cards ? OrthographicCamera{-3, 3, 2, -2, 0.1f, 16}
                                      : OrthographicCamera{-1.15f, 1.15f, 1.15f, -1.15f, 0.1f, 16};
    if (cards) {
        const auto material = [&](std::string_view name) -> const MeshMaterial& {
            const auto* mesh = dynamic_cast<const Mesh*>(asset.scene_->GetObjectByName(name));
            Expect(mesh && mesh->material_.Phong(), "A named OBJ card lost its Phong material");
            return mesh->material_;
        };
        const auto& diffuse        = material("Repeated Diffuse").map_;
        const auto& emission       = material("Emission").Phong()->emissive_map_;
        const auto& opacity        = material("Opacity");
        const auto& alpha          = opacity.Phong()->alpha_map_;
        const auto& specular       = material("Specular").Phong()->specular_map_;
        const auto* bump           = material("Bump").Phong();
        const auto& reliefMaterial = material("Relief");
        const auto* relief         = reliefMaterial.Phong();
        Expect(
            diffuse && emission && alpha && specular && bump->bump_map_ && relief->normal_map_ &&
                relief->displacement_map_,
            "One or more MTL texture slots were not decoded");
        Expect(
            diffuse->ColorSpace() == TextureColorSpace::SRGB &&
                alpha->ColorSpace() == TextureColorSpace::LINEAR &&
                diffuse->Sampling().wrap_u_ == TextureSampling::Wrap::REPEAT &&
                diffuse->Sampling().mipmap_ == TextureSampling::Mipmap::LINEAR &&
                diffuse->Coordinates().scale_.y_ == 1.5f &&
                std::abs(diffuse->Coordinates().offset_.y_ + 0.7f) < 1e-6f,
            "MTL color space, repeat, or reflected UV transform was lost");
        Expect(
            Texture::ImageSource(diffuse) == Texture::ImageSource(emission) &&
                Texture::ImageSource(alpha) == Texture::ImageSource(specular) &&
                Texture::ImageSource(alpha) == Texture::ImageSource(relief->displacement_map_),
            "Independent MTL transforms uploaded duplicate copies of the same texture");
        Expect(
            opacity.Transparent() && opacity.opacity_ == 0.7f &&
                std::abs(reliefMaterial.opacity_ - 0.86f) < 1e-6f &&
                relief->displacement_scale_ == 0.5f && relief->displacement_bias_ == -0.1f &&
                relief->normal_scale_.y_ == -1 && bump->bump_scale_ == 0.22f,
            "MTL dissolve, tangent reflection, or height controls were not retained");
        const auto* reliefMesh = dynamic_cast<const Mesh*>(asset.scene_->GetObjectByName("Relief"));
        Expect(
            reliefMesh->GetGeometry()->Vertices().front().normal_.x_ < -0.3f,
            "An OBJ displacement map lost the generated corner normal");
        camera.position_.Set(0, 0, 6);
    } else {
        if (path.filename() == "male02.obj") {
            std::size_t                  triangles = 0;
            std::set<const Texture*>     images;
            std::vector<const Object3D*> pending{asset.scene_.get()};
            while (!pending.empty()) {
                const auto* object = pending.back();
                pending.pop_back();
                if (const auto* mesh = dynamic_cast<const Mesh*>(object)) {
                    triangles += mesh->GetGeometry()->Indices().size() / 3;
                    const auto& image = Texture::ImageSource(mesh->material_.map_);
                    Expect(image != nullptr, "The pinned OBJ mesh lost its diffuse JPEG");
                    images.insert(image.get());
                }
                for (const auto& child : object->Children()) {
                    pending.push_back(child.get());
                }
            }
            Expect(
                triangles == 5004 && images.size() == 3,
                "The pinned OBJ did not retain all its triangles and shared images");
        }
        const auto bounds = SceneBounds::From(*asset.scene_);
        Expect(bounds.has_value(), "The OBJ reference has no scene bounds");
        const auto [minimum, maximum] = *bounds;
        const float extent =
            std::max({maximum.x_ - minimum.x_, maximum.y_ - minimum.y_, maximum.z_ - minimum.z_});
        Expect(extent > 0, "The OBJ reference has an empty extent");
        const float scale = 1.8f / extent;
        asset.scene_->scale_.Set(scale, scale, scale);
        asset.scene_->position_.Set(
            -0.5f * scale * (maximum.x_ + minimum.x_),
            -0.5f * scale * (maximum.y_ + minimum.y_),
            -0.5f * scale * (maximum.z_ + minimum.z_));
        camera.position_.Set(1.25f, 0.4f, 3.2f);
    }
    camera.LookAt(0, 0, 0);
    Scene scene;
    scene.Add(asset.scene_);
    scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 1.45f));
    auto key = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 0.7f);
    key->position_.Set(0.4f, 0.6f, 2);
    scene.Add(std::move(key));
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0.06f, 0.1f, 0.14f, 1});
    auto image = renderer.RenderToImage(SceneView{scene, camera}, size);
    ExpectPixel(image, 0, 0, {15, 26, 36, 255});
    std::cout << "OBJ material bindings and rendered reference passed\n";
    return image;
}

/**
 * @brief Ensure textual glTF loads its triangle and preserves unlit blend coverage.
 */
void TestGltfLoading() {
    const auto asset =
        XOS::Nerion::GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-triangle.gltf");
    const auto* node = asset.scene_->GetObjectByName("Triangle");
    Expect(node && node->Children().size() == 1, "Textual glTF did not load its mesh node");
    const auto* mesh = dynamic_cast<const XOS::Nerion::Mesh*>(node->Children().front().get());
    Expect(
        mesh && mesh->GetGeometry()->Vertices().size() == 3,
        "Textual glTF did not decode its embedded triangle");
    Expect(
        !mesh->material_.Lit() && mesh->material_.Transparent() &&
            mesh->material_.color_.a_ == 0.5f,
        "Blended glTF unlit material did not retain its shading model and opacity");
}

/**
 * @brief Verify 64-bit FBX IDs, hierarchy, wrapped arrays and independently indexed UVs.
 */
void TestFbxLoading() {
    using namespace XOS::Nerion;
    const auto asset =
        ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "fbx-concave.fbx");
    const auto* group = asset.scene_->GetObjectByName("Assembly");
    const auto* node  = group ? group->GetObjectByName("Polygon") : nullptr;
    Expect(
        node && node->Parent() == group && node->Children().size() == 1,
        "ASCII FBX should preserve its authored hierarchy");
    const auto* mesh = dynamic_cast<const Mesh*>(node->Children().front().get());
    Expect(
        mesh && mesh->GetGeometry()->Indices().size() == 9,
        "ASCII FBX should triangulate a five-corner concave polygon");
    Expect(
        mesh->GetGeometry()->Vertices().front().uv_.y_ == 1,
        "FBX bottom-up UVs should sample the corresponding NXR texel");
    Expect(
        mesh->material_.Lambert() && std::abs(mesh->material_.color_.r_ - 0.214041f) < 0.00001f,
        "ASCII FBX should preserve its authored Lambert shading model and linear tint");
    const auto bounds = SceneBounds::From(*asset.scene_);
    Expect(
        bounds && bounds->minimum_.x_ == 0.25f && bounds->maximum_.x_ == 2.25f,
        "ASCII FBX object translation should affect world bounds");
}

/**
 * @brief Verify progressive channel weights and sparse remapping through FBX material splits.
 */
void TestFbxBlendShapeImport() {
    using namespace XOS::Nerion;

    const auto asset = ModelLoader{}.Load(
        std::filesystem::path{NXR_TEXTURE_FIXTURES} / "fbx-progressive-shape.fbx");
    const auto* node = asset.scene_->GetObjectByName("Panel");
    Expect(node && node->Children().size() == 2, "FBX fixture must split into two materials");
    const auto& first  = dynamic_cast<const Mesh&>(*node->Children()[0]);
    const auto& second = dynamic_cast<const Mesh&>(*node->Children()[1]);
    const auto& state  = first.GetMorphWeights();
    Expect(state && state == second.GetMorphWeights(), "Material splits must share FBX controls");
    const auto* other = asset.scene_->GetObjectByName("OtherPanel");
    Expect(other && !other->Children().empty(), "Missing the second FBX geometry instance");
    const auto& independent =
        dynamic_cast<const Mesh&>(*other->Children().front()).GetMorphWeights();
    Expect(independent && independent != state, "FBX model instances must have separate controls");

    // The full target is named by its channel and can be addressed by the common model API.
    Expect(first.GetMorphTargetIndex("Bend") == 2, "FBX channel is missing its public name");
    Expect(first.GetMorphTargetIndex("Half") == 1, "FBX in-between shape name was not preserved");
    const auto weights = state->Values();
    const auto active  = state->ResolvedValues();
    Expect(
        weights.size() == 4 && weights[2] == 0.75f && weights[3] == 0.25f,
        "FBX authored defaults were not preserved");
    Expect(
        active[0] == 0 && active[1] == 0.5f && active[2] == 0.5f && active[3] == 0.25f,
        "The progressive FBX channel must interpolate between its two nearest shapes");

    for (const auto* mesh : {&first, &second}) {
        const auto& geometry = *mesh->GetGeometry();
        const auto  targets  = geometry.MorphTargets();
        const auto  vertices = geometry.Vertices();
        const auto  shared   = std::ranges::find_if(vertices, [](const Vertex& vertex) {
            return vertex.position_.x_ == 5 && vertex.position_.y_ == 5;
        });
        Expect(shared != vertices.end(), "A material split lost the shared control point");
        const auto index    = static_cast<std::size_t>(shared - vertices.begin());
        const auto position = targets[2].positions_[index];
        const auto normal   = targets[2].normals_[index];
        Expect(
            position.x_ == 0.5f && position.y_ == 0.5f && position.z_ == 0.125f,
            "FBX geometric scale or translation was applied incorrectly to position deltas");
        Expect(
            normal.x_ == 0.125f && normal.y_ == 0.125f && normal.z_ == -0.5f,
            "FBX normal delta missed inverse-transpose or base normal normalization");
        Expect(
            targets[3].positions_[0].y_ == 0.25f,
            "Blender-style sparse per-point weights were not applied");
    }

    // Jump across the neutral pose and confirm only this instance resolves its negative key.
    state->Set(2, -0.5f);
    Expect(
        active[0] == 0.5f && active[1] == 0 && active[2] == 0 && active[3] == 0.25f,
        "FBX negative control did not blend towards the negative shape");
    Expect(independent->Values()[2] == 0.75f, "Changing one FBX instance changed another");
    Expect(
        asset.SetMorphWeight("Bend", 0.25f) == 4 && active[1] == 0.5f && active[2] == 0,
        "Named FBX edits must propagate across material splits and interpolate from neutral");
}

/**
 * @brief Verify FBX take bounds, animated pivots, Euler turns and instance-wide morph binding.
 */
void TestFbxAnimationImport() {
    using namespace XOS::Nerion;

    const auto path  = std::filesystem::path{NXR_TEXTURE_FIXTURES} / "fbx-progressive-shape.fbx";
    const auto asset = FBXLoader{}.Load(path);
    Expect(
        asset.animations_.size() == 1 && asset.animations_[0]->name_ == "Expression" &&
            asset.animations_[0]->duration_ == 2,
        "FBX stack range or name was lost");
    const auto* control = asset.scene_->GetObjectByName("AnimatedControl");
    auto*       spinner = asset.scene_->GetObjectByName("Spinner");
    Expect(
        control && spinner && !control->matrix_, "FBX animation did not bind editable transforms");
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    mixer.SetTime(1);
    constexpr float kRotatedUnit = 0.70710678f;
    Expect(
        std::abs(control->position_.x_ - (2 - kRotatedUnit)) < 0.0001f &&
            std::abs(control->position_.y_ - (2 - kRotatedUnit)) < 0.0001f &&
            control->scale_.y_ == 1.5f,
        "FBX pivot or animated TRS evaluated incorrectly");
    Expect(
        spinner->quaternion_ && std::abs((*spinner->quaternion_)[2]) > 0.9999f,
        "A full authored Euler turn collapsed into a constant quaternion");
    for (const auto& mesh : asset.MorphMeshes()) {
        const auto& state = mesh->GetMorphWeights();
        Expect(
            state->Values()[2] == 0.5f && state->Values()[3] == 0.25f &&
                state->ResolvedValues()[1] == 1.0f && state->ResolvedValues()[2] == 0,
            "FBX mixer did not bind the progressive channel across geometry instances");
    }
    Expect(
        asset.SetMorphWeight("Pinch", 0.375f) == 4,
        "The FBX model should expose the unkeyed independent shape");
    spinner->position_.y_ = 3;
    mixer.Update(0.125);
    Expect(spinner->position_.y_ == 3, "An FBX rotation-only track overwrote translation");
    for (const auto& mesh : asset.MorphMeshes()) {
        Expect(
            mesh->GetMorphWeights()->Values()[3] == 0.375f,
            "FBX animation overwrote an independently controlled morph channel");
    }

    // Sample a take that starts between stored keys and map its first frame to mixer time zero.
    const auto take = FBXLoader{}.Load(path, FBXLoader::ClipRange::TAKE);
    Expect(
        take.animations_.size() == 1 && take.animations_[0]->duration_ == 1,
        "FBX take did not use its declared LocalStart and LocalStop");
    mixer.ClipAction(take.animations_[0]).Play();
    for (const auto& mesh : take.MorphMeshes()) {
        Expect(
            mesh->GetMorphWeights()->Values()[2] == 0.25f,
            "The trimmed FBX clip did not sample its start boundary");
    }
}

/**
 * @brief Verify the loader reads both factors and decodes shared source images by their role.
 */
void TestGltfSpecular() {
    const auto asset =
        XOS::Nerion::GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-specular.gltf");
    const auto* node = asset.scene_->GetObjectByName("SpecularTriangle");
    Expect(node && node->Children().size() == 1, "Missing the glTF specular fixture");
    const auto* mesh     = dynamic_cast<const XOS::Nerion::Mesh*>(node->Children().front().get());
    const auto* material = mesh ? mesh->material_.Standard() : nullptr;
    Expect(
        material && material->ior_ == 1.45f && material->specular_intensity_ == 0.625f &&
            material->specular_color_.r_ == 0.25f && material->specular_color_.g_ == 1.5f &&
            material->specular_color_.b_ == 0.75f,
        "glTF specular and IOR factors were not preserved");
    Expect(
        material->specular_color_map_ && material->specular_intensity_map_ &&
            material->specular_color_map_->ColorSpace() == XOS::Nerion::TextureColorSpace::SRGB &&
            material->specular_intensity_map_->ColorSpace() == XOS::Nerion::TextureColorSpace::LINEAR,
        "glTF reused a texture with the wrong transfer function");
}

/**
 * @brief Verify sparse deltas, node overrides, sibling primitive state and sampler grouping.
 */
void TestMorphAnimation() {
    const auto asset =
        XOS::Nerion::GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-morph.gltf");
    const auto meshes = [&](std::string_view name) {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 2, "Missing the multi-primitive morph fixture");
        const auto* first  = dynamic_cast<const XOS::Nerion::Mesh*>(node->Children()[0].get());
        const auto* second = dynamic_cast<const XOS::Nerion::Mesh*>(node->Children()[1].get());
        Expect(
            first && second && first->GetMorphWeights() == second->GetMorphWeights(),
            "One glTF node must animate the weights of all its primitives");
        return first;
    };
    const auto& original  = *meshes("Default");
    const auto& animated  = *meshes("Override");
    const auto& defaults  = original.GetMorphWeights();
    const auto& overrides = animated.GetMorphWeights();
    Expect(defaults != overrides, "Instanced glTF nodes must have independent morph influences");
    Expect(
        defaults->Values()[0] == 0.2f && defaults->Values()[1] == 0.4f &&
            overrides->Values()[0] == 0 && overrides->Values()[1] == 0.75f,
        "glTF node weights must override mesh defaults");
    const auto target = animated.GetMorphTargetIndex("Move");
    Expect(target.has_value(), "Morph target name was not imported");
    const auto& data = animated.GetGeometry()->MorphTargets()[*target].positions_;
    Expect(
        data.size() == 3 && data[0].x_ == 0 && data[2].x_ == 0.375f,
        "Sparse accessor did not supply a zero base and the nonzero delta");
    constexpr std::array expected{
        std::pair{"Linear",     XOS::Nerion::Vec2{0.5f, 1.0f}},
        std::pair{  "Step",     XOS::Nerion::Vec2{0.0f, 0.5f}},
        std::pair{ "Cubic", XOS::Nerion::Vec2{0.75f, -0.125f}},
    };
    XOS::Nerion::AnimationMixer mixer;
    for (const auto& [name, values] : expected) {
        const auto clip = std::ranges::find_if(
            asset.animations_, [name](const auto& value) { return value->name_ == name; });
        Expect(clip != asset.animations_.end(), "Missing morph animation clip");
        mixer.ClipAction(*clip).Play();
        mixer.SetTime(1.0);
        Expect(
            std::abs(overrides->Values()[0] - values.x_) < 0.00001f &&
                std::abs(overrides->Values()[1] - values.y_) < 0.00001f,
            "Wrong morph animation sample");
        Expect(
            defaults->Values()[0] == 0.2f && defaults->Values()[1] == 0.4f,
            "Animation changed a different mesh instance");
    }
    const auto model =
        XOS::Nerion::ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-morph.gltf");
    Expect(model.MorphMeshes().size() == 4, "ModelAsset did not expose all morphable primitives");
    Expect(model.SetMorphWeight("Move", 0.375f) == 4, "ModelAsset did not set every named target");
    for (const auto& mesh : model.MorphMeshes()) {
        Expect(
            mesh->GetMorphWeights()->Values()[0] == 0.375f,
            "A mesh primitive did not receive the model-level morph weight");
    }
    Expect(model.SetMorphWeight("Missing", 1) == 0, "A missing morph name matched a mesh");
}

/**
 * @brief Validate reparenting, subtree lookup, cycle rejection and removal.
 */
void TestSceneOwnership() {
    XOS::Nerion::Scene scene;
    // Node used as the new parent.
    auto first = std::make_shared<XOS::Nerion::Group>();
    // Node moved under the new parent.
    auto second  = std::make_shared<XOS::Nerion::Group>();
    first->name_ = "first";
    scene.Add(first);
    scene.Add(second);
    first->Add(second);
    Expect(
        second->Parent() == first.get() && scene.Children().size() == 1,
        "Reparenting did not update both parents");
    Expect(scene.GetObjectByName("first") == first.get(), "Name lookup failed");
    // Tracks the expected cycle rejection separately from the tree state.
    bool rejected = false;
    try {
        second->Add(first);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected && second->Parent() == first.get(), "A cycle changed the scene hierarchy");
    Expect(scene.Remove(*first) && first->Parent() == nullptr, "Removing a scene node failed");
}

/**
 * @brief Verify clipping, group filtering, pixel ratio and ordered View composition.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestCompositing(XOS::Nerion::Isolated& renderer) {
    renderer.SetClearColor({0, 0, 0, 1});
    // Blue background and two overlapping foreground canvases.
    XOS::Nerion::Canvas2D background, red, green;
    background.FillRect({0, 0, 64, 64}, {0, 0, 1, 1});
    red.FillRect({0, 0, 50, 50}, {1, 0, 0, 1});
    green.FillRect({10, 10, 20, 20}, {0, 1, 0, 1});

    // Tree exercising insertion order, clipping, and group filters.
    XOS::Nerion::ViewGroup root;
    root.Add(XOS::Nerion::CanvasView{background});
    // Filtered group whose children must be composited as one layer.
    auto& group = root.Add(XOS::Nerion::ViewGroup{});
    group.SetBounds({16, 8, 24, 24});
    group.SetFilters({XOS::Nerion::ViewFilter::Grayscale(), XOS::Nerion::ViewFilter::Opacity(0.5f)});
    group.Add(XOS::Nerion::CanvasView{red});
    group.Add(XOS::Nerion::CanvasView{green});
    // Result used to test individual colored regions.
    const auto image = renderer.RenderToImage(root, {64, 64});
    ExpectPixel(image, 2, 2, {0, 0, 255, 255});
    ExpectPixel(image, 18, 10, {27, 27, 155, 255});
    ExpectPixel(image, 30, 23, {91, 91, 219, 255});
    ExpectPixel(image, 40, 22, {0, 0, 255, 255});
    ExpectPixel(image, 30, 52, {0, 0, 255, 255});

    group.SetFilters({XOS::Nerion::ViewFilter::Opacity(0)});
    // High-density render with the filtered subtree disabled by opacity.
    const auto hidden = renderer.RenderToImage(root, {128, 128}, 2);
    ExpectPixel(hidden, 60, 46, {0, 0, 255, 255});

    // The last View paints above its siblings and can be hidden without repainting them.
    XOS::Nerion::Canvas2D hud;
    hud.FillRect({0, 0, 8, 8}, {1, 1, 0, 1});
    auto& overlay = root.Add(XOS::Nerion::CanvasView{hud});
    renderer.UpdateView(root, {64, 64});
    ExpectPixel(renderer.ComposeToImage(root, {64, 64}), 2, 2, {255, 255, 0, 255});
    overlay.visible_ = false;
    ExpectPixel(renderer.ComposeToImage(root, {64, 64}), 2, 2, {0, 0, 255, 255});

    // Rectangles in the same batch must preserve painter order when both are translucent.
    XOS::Nerion::Canvas2D translucent;
    translucent.FillRect({0, 0, 16, 16}, {1, 0, 0, 0.5f});
    translucent.FillRect({8, 0, 16, 16}, {0, 1, 0, 0.5f});
    const auto blended = renderer.RenderToImage(XOS::Nerion::CanvasView{translucent}, {32, 32});
    ExpectPixel(blended, 4, 4, {128, 0, 0, 255}, 1);
    ExpectPixel(blended, 12, 4, {64, 128, 0, 255}, 1);
    ExpectPixel(blended, 20, 4, {0, 128, 0, 255}, 1);
}

/**
 * @brief Verify depth occlusion regardless of the order meshes are submitted.
 * @param renderer Renderer instance used by the test or capture.
 * @return The test frame read back from the renderer.
 */
XOS::Nerion::Image TestDepth(XOS::Nerion::Isolated& renderer) {
    renderer.SetClearColor({0, 0, 0, 1});
    XOS::Nerion::Scene scene;
    // Camera looking down the Z axis for controlled pixel positions.
    XOS::Nerion::PerspectiveCamera camera;
    // Box vertices shared by the near and far meshes.
    const auto geometry = XOS::Nerion::Geometry::Box();
    // Red mesh expected to win the depth test.
    auto near = std::make_shared<XOS::Nerion::Mesh>(
        geometry,
        XOS::Nerion::MeshBasicMaterial{
            {1, 0, 0, 1},
            {}
    });
    // Green mesh submitted last, behind the red mesh.
    auto far = std::make_shared<XOS::Nerion::Mesh>(
        geometry,
        XOS::Nerion::MeshBasicMaterial{
            {0, 1, 0, 1},
            {}
    });
    far->position_.z_ = -1;
    scene.Add(near);
    scene.Add(far);
    Expect(
        renderer.Render(scene, camera) == XOS::Nerion::FrameStatus::SKIPPED,
        "Rendering without a surface should skip cleanly");
    // Image returned for optional visual comparison.
    auto result = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {96, 96});
    ExpectPixel(result, 48, 48, {255, 0, 0, 255});
    ExpectPixel(result, 1, 1, {0, 0, 0, 255});
    return result;
}

/**
 * @brief Verify uniform opacity, alpha coverage and depth-tested blending across material types.
 * @param renderer Device used for offscreen transparency checks.
 */
void TestMaterialOpacity(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetClearColor({0, 0, 0, 1});

    // A single front-facing surface prevents the back of a closed mesh from blending twice.
    const auto geometry = std::make_shared<Geometry>(
        std::vector<Vertex>{
            {{-0.8f, -0.8f, 0}, {0, 1}},
            { {0.8f, -0.8f, 0}, {1, 1}},
            { {-0.8f, 0.8f, 0}, {0, 0}},
            {  {0.8f, 0.8f, 0}, {1, 0}},
    },
        std::vector<std::uint32_t>{2, 0, 3, 3, 0, 1});

    // Submit the nearer red surface first. The farther surface must blend first.
    const auto front    = std::make_shared<Mesh>(geometry, Color{1, 0, 0, 1});
    front->position_.z_ = 0.5f;
    MeshStandardMaterial standard;
    standard.color_      = {0, 0, 0, 0.8f};
    standard.emissive_   = {0, 1, 0, 1};
    standard.alpha_test_ = 0.75f;
    standard.opacity_    = 0.5f;
    const auto behind    = std::make_shared<Mesh>(geometry, standard);
    const auto model     = std::make_shared<Group>();
    Scene      scene;
    model->Add(front);
    model->SetOpacity(0.5f);
    scene.Add(model);
    scene.Add(behind);

    // Match the sorting assertion under both camera projection conventions.
    const PerspectiveCamera camera;
    const SceneView         view{scene, camera};
    const auto              capture = [&] { return renderer.RenderToImage(view, {32, 32}); };
    ExpectPixel(capture(), 16, 16, {128, 64, 0, 255});
    const OrthographicCamera ortho;
    ExpectPixel(
        renderer.RenderToImage(SceneView{scene, ortho}, {32, 32}), 16, 16, {128, 64, 0, 255});

    // Phong retains the same coverage boundary, including in a floating-point attachment.
    MeshPhongMaterial phong;
    phong.color_      = standard.color_;
    phong.emissive_   = standard.emissive_;
    phong.alpha_test_ = standard.alpha_test_;
    phong.opacity_    = standard.opacity_;
    behind->material_ = phong;
    renderer.SetOutputTransform({.linear_hdr_ = true});
    ExpectPixel(capture(), 16, 16, {128, 64, 0, 255});
    renderer.SetOutputTransform({});

    // An opaque foreground occludes both translucent meshes even when added last.
    const auto blocker    = std::make_shared<Mesh>(geometry, Color{0, 0, 1, 1});
    blocker->position_.z_ = 1.0f;
    scene.Add(blocker);
    ExpectPixel(capture(), 16, 16, {0, 0, 255, 255});

    // Texture alpha and uniform opacity multiply, including the exported alpha channel.
    blocker->visible_          = false;
    behind->material_.opacity_ = 0;
    front->material_.map_      = std::make_shared<Texture>(Image{
        1, 1, {255, 255, 255, 128}
    });
    model->SetOpacity(1.0f);
    front->material_.opacity_ = 0.5f;
    renderer.SetTransparentBackground(true);
    ExpectPixel(capture(), 16, 16, {64, 0, 0, 64});
    front->material_.opacity_     = 1;
    front->material_.transparent_ = true;
    ExpectPixel(capture(), 16, 16, {128, 0, 0, 128});

    // Object, ancestor, and material factors multiply the coverage without editing the material.
    front->material_.opacity_ = 0.5f;
    model->SetOpacity(0.5f);
    front->SetOpacity(0.5f);
    ExpectPixel(capture(), 16, 16, {16, 0, 0, 16});
    Expect(
        front->material_.opacity_ == 0.5f && front->Opacity() == 0.5f,
        "Scene traversal replaced the authored material or local opacity");

    // Restoring the parent permits a previously skipped mesh to enter the very next frame.
    model->SetOpacity(0.0f);
    ExpectPixel(capture(), 16, 16, {0, 0, 0, 0});
    model->SetOpacity(1.0f);
    front->SetOpacity(1.0f);
    ExpectPixel(capture(), 16, 16, {64, 0, 0, 64});
    front->material_.opacity_ = 0;
    ExpectPixel(capture(), 16, 16, {0, 0, 0, 0});

    // PBR coverage reads the green channel with its own mirrored coordinates. AO can stay
    // independently bound, and packing a second extension map must preserve those samples.
    const auto alpha = std::make_shared<const Texture>(
        Image{2, 1, {255, 0, 255, 255, 255, 128, 255, 255}},
        TextureColorSpace::LINEAR,
        TextureSampling{.magnification_ = TextureSampling::Filter::NEAREST});
    standard.color_.a_   = 1;
    standard.transparent_ = true;
    standard.alpha_test_ = 0;
    standard.alpha_map_ = Texture::WithCoordinates(
        alpha, {.offset_ = {1, 0}, .scale_ = {-1, 1}});
    standard.ao_map_ = std::make_shared<const Texture>(Image{1, 1, {0, 255, 255, 255}});
    behind->SetMaterial(standard);
    const auto separate = capture();
    ExpectPixel(separate, 12, 16, {0, 64, 0, 64});
    ExpectPixel(separate, 20, 16, {0, 0, 0, 0});
    auto& physical = *behind->GetMaterial().Standard();
    physical.diffuse_roughness_ = 0.4f;
    physical.diffuse_roughness_map_ = std::make_shared<const Texture>(
        Image{1, 1, {127, 255, 255, 255}});
    Expect(capture().pixels_ == separate.pixels_, "Packing the PBR alpha map changed coverage");
    physical.alpha_test_ = 0.75f;
    ExpectPixel(capture(), 12, 16, {0, 0, 0, 0});
    renderer.SetTransparentBackground(false);
}

/**
 * @brief Verify a glTF model fades while its materials retain independent opacity texture UVs.
 * @param renderer Device used for offscreen color and alpha checks.
 * @param convention Rotation sign used when reading the asset.
 * @return Captures with authored opacity and with a half-opacity root, in that order.
 */
std::array<XOS::Nerion::Image, 2> TestGltfOpacity(
    XOS::Nerion::Isolated&                              renderer,
    XOS::Nerion::GLTFLoader::TextureTransformConvention convention) {
    using namespace XOS::Nerion;
    const auto asset = GLTFLoader{}.Load(
        std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-alpha-uv.gltf", convention);
    // Resolve each fixture's single primitive to check the import before measuring the GPU output.
    const auto primitive = [&](std::string_view name) -> const Mesh& {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "The glTF fixture lost a mesh node");
        const auto* mesh = dynamic_cast<const Mesh*>(node->Children().front().get());
        Expect(mesh, "The glTF fixture lost a mesh primitive");
        return *mesh;
    };
    const auto& standard = primitive("Lit Alpha").material_;
    Expect(standard.Standard(), "The glTF fixture lost its PBR material");
    const auto& unlitMap    = primitive("Unlit Alpha").material_.map_;
    const auto& litMap      = standard.map_;
    const auto& emissiveMap = standard.Standard()->emissive_map_;
    const auto& primaryMap  = primitive("Primary UV").material_.map_;
    Expect(
        unlitMap && litMap && emissiveMap && primaryMap && unlitMap->Coordinates().channel_ == 1 &&
            litMap->Coordinates().channel_ == 3 && emissiveMap->Coordinates().channel_ == 2 &&
            primaryMap->Coordinates().channel_ == 0,
        "The glTF texture transform did not resolve each UV set");
    Expect(
        Texture::ImageSource(unlitMap) == primaryMap &&
            Texture::ImageSource(litMap) == primaryMap &&
            Texture::ImageSource(emissiveMap) == primaryMap,
        "The texture bindings duplicated the glTF image owner");

    Scene              scene;
    OrthographicCamera camera{-1.5f, 1.5f, 0.75f, -0.75f, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    scene.Add(asset.scene_);
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);

    // The left panel rotates UV1. The middle samples coverage through UV3 and emission through
    // flipped UV2. The right uses UV0 as a control. All three interpolate across texel boundaries.
    // With r187's rotation the left center reaches the opaque green texel, which the red tint
    // turns black. The resulting alpha distinguishes this case from sampling transparent black.
    constexpr PixelSize kSize{192, 96};
    const bool          khronos  = convention == GLTFLoader::TextureTransformConvention::KHRONOS;
    auto                imported = renderer.RenderToImage(view, kSize);
    ExpectPixel(imported, 32, 48, khronos ? Pixel{128, 0, 0, 128} : Pixel{0, 0, 0, 255});
    ExpectPixel(imported, 96, 48, {0, 64, 0, 64});
    ExpectPixel(imported, 160, 48, {0, 0, 64, 64});
    asset.scene_->SetOpacity(0.5f);
    auto faded = renderer.RenderToImage(view, kSize);
    ExpectPixel(faded, 32, 48, khronos ? Pixel{64, 0, 0, 64} : Pixel{0, 0, 0, 128});
    ExpectPixel(faded, 96, 48, {0, 32, 0, 32});
    ExpectPixel(faded, 160, 48, {0, 0, 32, 32});

    renderer.SetTransparentBackground(false);
    return {std::move(imported), std::move(faded)};
}

/**
 * @brief Verify glTF unlit coverage modes, back-face culling and mirrored winding.
 * @param renderer Device used for the offscreen RGBA checks.
 * @return Authored scene frame used by the pinned Three.js WebGL comparison.
 */
XOS::Nerion::Image TestGltfUnlitAlpha(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const auto asset =
        GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-unlit-alpha.gltf");
    auto* alphaMask = asset.scene_->GetObjectByName("AlphaMask");
    Expect(alphaMask && alphaMask->Children().size() == 1, "The glTF mask fixture lost its node");
    const auto* masked = dynamic_cast<const Mesh*>(alphaMask->Children().front().get());
    Expect(
        masked && !masked->material_.Lit() &&
            masked->material_.unlit_.alpha_mode_ == MeshBasicOptions::AlphaMode::MASK &&
            masked->material_.map_ && masked->material_.map_->Coordinates().channel_ == 1,
        "An unlit glTF mask lost its shading model or texture channel");

    Scene scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);
    constexpr PixelSize kSize{192, 128};
    auto                image = renderer.RenderToImage(view, kSize);

    // Each top panel has an opaque blue quad behind it. A mask hole must leave that depth
    // visible, and a sample exactly equal to the cutoff remains opaque.
    ExpectPixel(image, 13, 32, {255, 0, 0, 255});
    ExpectPixel(image, 51, 32, {255, 0, 0, 255});
    ExpectPixel(image, 77, 32, {0, 0, 255, 255});
    ExpectPixel(image, 102, 32, {0, 0, 255, 255});
    ExpectPixel(image, 115, 32, {0, 255, 0, 255});
    ExpectPixel(image, 141, 32, {0, 0, 255, 255});
    ExpectPixel(image, 179, 32, {128, 128, 127, 255});

    // A reversed triangle is visible only on a two-sided material. Mirroring the model
    // changes the raster winding without turning its authored front into a back face.
    ExpectPixel(image, 32, 96, {0, 0, 0, 0});
    ExpectPixel(image, 96, 96, {0, 255, 255, 255});
    ExpectPixel(image, 160, 96, {255, 0, 255, 255});

    alphaMask->SetOpacity(0.5f);
    const auto faded = renderer.RenderToImage(view, kSize);
    ExpectPixel(faded, 102, 32, {0, 0, 255, 255});
    ExpectPixel(faded, 115, 32, {0, 128, 127, 255});
    renderer.SetTransparentBackground(false);
    return image;
}

/**
 * @brief Verify imported RGB, sparse RGBA, and vertex color on skinned morph meshes.
 * @param renderer Device used to render both poses and read back RGBA.
 * @return Rest and animated frames in the order expected by the WebGL reference.
 */
std::array<XOS::Nerion::Image, 2> TestGltfVertexColors(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const auto asset =
        GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-vertex-colors.gltf");
    const auto findMesh = [&](std::string_view name) -> const Mesh& {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "The vertex color fixture lost a node");
        const auto* mesh = dynamic_cast<const Mesh*>(node->Children().front().get());
        Expect(mesh, "The vertex color fixture lost a primitive");
        return *mesh;
    };
    const auto rgb  = findMesh("NormalizedRGB").GetGeometry()->Colors();
    const auto mask = findMesh("SparseMask").GetGeometry()->Colors();
    Expect(
        rgb.size() == 4 && rgb[0].r_ == 1.0f && rgb[0].a_ == 1.0f && rgb[1].b_ == 1.0f,
        "Normalized RGB did not decode with implicit opaque alpha");
    Expect(
        mask.size() == 4 && mask[0].a_ == 0.0f && mask[1].a_ == 1.0f && mask[2].a_ == 0.0f &&
            mask[3].a_ == 1.0f,
        "Sparse normalized COLOR_0 did not preserve its covered vertices");
    const auto& animated    = findMesh("AnimatedUnlit");
    const auto& animatedLit = findMesh("AnimatedLit");
    Expect(
        animated.skin_ && animated.GetMorphWeights() && !animated.GetGeometry()->Colors().empty() &&
            animatedLit.skin_ && animatedLit.GetMorphWeights() &&
            !animatedLit.GetGeometry()->Colors().empty() &&
            findMesh("DefaultWhite").GetGeometry()->Colors().empty(),
        "The fixture lost a skinned morph stream or allocated an unnecessary white stream");

    Scene scene;
    scene.Add(asset.scene_);
    auto light = std::make_shared<DirectionalLight>(Color{1, 0.9f, 0.78f, 1}, 2.4f);
    light->position_.Set(0.2f, 2, 4);
    scene.Add(light);
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    Expect(asset.animations_.size() == 1, "The vertex color fixture lost its animation clip");
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_.front()).Play();
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);
    constexpr PixelSize kSize{192, 128};
    auto                rest = renderer.RenderToImage(view, kSize);

    // Compare both sides of the RGB ramp and test that sparse alpha leaves the blue backdrop.
    const auto left  = ReadPixel(rest, 20, 32);
    const auto right = ReadPixel(rest, 44, 32);
    Expect(
        left[0] > left[2] + 90 && right[2] > right[0] + 90 && left[1] == 64 && right[1] == 64 &&
            left[3] == 255 && right[3] == 255,
        "Unlit geometry did not interpolate normalized RGB in linear space");
    ExpectPixel(rest, 79, 32, {0, 0, 255, 255});
    ExpectPixel(rest, 113, 32, {51, 255, 0, 255});
    const auto opaque = ReadPixel(rest, 145, 32);
    Expect(opaque[0] > 12 && opaque[3] == 255, "Opaque PBR lost its colored vertex coverage");
    ExpectPixel(rest, 160, 96, {255, 255, 0, 255});

    // Vertex color only multiplies the base layer. With the direct light off, both ends of
    // the PBR ramp retain the same sRGB emissive texel decoded and scaled in linear space.
    const auto* standard = findMesh("LitOpaque").material_.Standard();
    Expect(
        standard && standard->emissive_intensity_ == 3.5f && standard->emissive_map_ &&
            standard->emissive_map_->ColorSpace() == TextureColorSpace::SRGB,
        "glTF emissive strength or emissive encoding did not survive import");
    light->intensity_   = 0;
    const auto emissive = renderer.RenderToImage(view, kSize);
    ExpectPixel(emissive, 145, 32, {16, 30, 24, 255});
    ExpectPixel(emissive, 173, 32, {16, 30, 24, 255});
    light->intensity_ = 2.4f;

    // Sample inside the original silhouette and outside the animated one. An overlapping sample
    // retains partial coverage from its vertex alpha in both poses.
    const auto leftFoot = ReadPixel(rest, 10, 96);
    Expect(
        leftFoot[0] > 12 && leftFoot[3] > 45 && leftFoot[3] < 100, "Animated unlit alpha was lost");
    mixer.SetTime(0.6f);
    auto moved = renderer.RenderToImage(view, kSize);
    ExpectPixel(moved, 10, 96, {0, 0, 0, 0});
    const auto overlap = ReadPixel(moved, 36, 90);
    Expect(overlap[3] > 40 && overlap[3] < 200, "Deformation dropped interpolated vertex alpha");
    const auto litOverlap = ReadPixel(moved, 101, 88);
    Expect(
        litOverlap[0] > 10 && litOverlap[3] > 50 && litOverlap[3] < 215,
        "Deformed PBR lost vertex color");
    renderer.SetTransparentBackground(false);
    return {std::move(rest), std::move(moved)};
}

/**
 * @brief Verify nested scale, XYZ rotation order, and the up axis of a vertical camera.
 * @param renderer Device used for the offscreen image comparisons.
 */
void TestCameraTransforms(XOS::Nerion::Isolated& renderer) {
    renderer.SetClearColor({0, 0, 0, 1});

    // The parent scales the offset along Y before applying Z and X rotations.
    XOS::Nerion::Scene  scene;
    const auto  parent      = std::make_shared<XOS::Nerion::Group>();
    const float quarterTurn = std::numbers::pi_v<float> / 2;
    parent->scale_.Set(1, 1.5f, 1);
    parent->rotation_.Set(quarterTurn, 0, quarterTurn);
    const auto mesh = std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(0.3f, 0.3f, 0.3f),
        XOS::Nerion::MeshBasicMaterial{
            {0, 0, 1, 1},
            {}
    });
    mesh->position_.y_ = 0.8f;
    parent->Add(mesh);
    scene.Add(parent);

    // The transformed box lands on the left. Applying the two rotations in reverse would not.
    XOS::Nerion::PerspectiveCamera camera;
    const auto             image = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {96, 96});
    ExpectPixel(image, 13, 48, {0, 0, 255, 255});
    ExpectPixel(image, 48, 48, {0, 0, 0, 255});

    // A vertical view must still project a centered object with a valid basis.
    mesh->position_ = {};
    camera.position_.Set(0, 4, 0);
    const auto vertical = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {96, 96});
    ExpectPixel(vertical, 48, 48, {0, 0, 255, 255});
}

/**
 * @brief Verifies equal projected sizes at two depths and normalized linear depth output.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestOrthographicCamera(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene      scene;
    const auto geometry = Geometry::Box(0.4f, 0.4f, 0.4f);
    const auto near     = std::make_shared<Mesh>(
        geometry,
        MeshBasicMaterial{
                {1, 0, 0, 1}
    });
    const auto far = std::make_shared<Mesh>(
        geometry,
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    near->position_.Set(-0.5f, 0, 1);
    far->position_.Set(0.5f, 0, -1);
    scene.Add(near);
    scene.Add(far);
    const OrthographicCamera camera{-1, 1, 1, -1, 0, 8};
    SceneView                view{scene, camera};
    constexpr PixelSize      size{100, 100};
    const auto               color = renderer.RenderToImage(view, size);
    ExpectPixel(color, 25, 50, {255, 0, 0, 255});
    ExpectPixel(color, 75, 50, {0, 0, 255, 255});
    unsigned red = 0, blue = 0;
    for (int x = 0; x < size.width_; ++x) {
        const auto sampled = ReadPixel(color, x, 50);
        red += sampled[0] == 255;
        blue += sampled[2] == 255;
    }
    Expect(red == 20 && blue == 20, "Orthographic size changed with depth");
    view.SetDepthVisualization(true);
    const auto depth = renderer.RenderToImage(view, size);
    ExpectPixel(depth, 25, 50, {89, 89, 89, 255});
    ExpectPixel(depth, 75, 50, {153, 153, 153, 255});
}

/**
 * @brief Render a translated model through both cameras after framing a narrow View.
 * @param renderer Device used to verify the complete scene-to-image path.
 * @param output Optional path to exercise PNG export through the same standalone entry point.
 */
void TestCameraFraming(
    XOS::Nerion::Isolated& renderer, const std::filesystem::path& output = {}) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{120, 200};
    Scene               scene;
    scene.background_ = Color{0, 0, 0, 1};
    const auto group = scene.CreateChild<Group>();
    group->position_.Set(1000, -300, 2048);
    group->CreateChild<Mesh>(Geometry::Box(18, 10, 2), MeshBasicMaterial{.color_ = {1, 0, 0, 1}});

    PerspectiveCamera              perspective;
    OrthographicCamera             orthographic;
    const std::array<Camera*, 2>    cameras{&perspective, &orthographic};
    for (auto* camera : cameras) {
        Expect(camera->Frame(*group, size, 1.2f), "Could not fit the translated model");
        if (camera == &perspective && !output.empty()) {
            // Export the first frame directly so the API cannot depend on a painted View.
            renderer.SavePng(scene, *camera, output, size);
            Expect(std::filesystem::file_size(output) > 32, "Standalone camera PNG was empty");
        }
        const auto image = renderer.RenderToImage(scene, *camera, size);
        ExpectPixel(image, 60, 100, {255, 0, 0, 255});
        ExpectPixel(image, 22, 100, {255, 0, 0, 255});
        ExpectPixel(image, 97, 100, {255, 0, 0, 255});
        ExpectPixel(image, 3, 100, {0, 0, 0, 255});
        ExpectPixel(image, 116, 100, {0, 0, 0, 255});
    }
    std::cout << "Perspective and orthographic framing preserved visible coverage and padding\n";
}

/**
 * @brief Verify RGB decoding and unchanged linear alpha in a native material texture.
 * @param renderer Device used for the offscreen readback.
 */
void TestTextureColorSpace(XOS::Nerion::Isolated& renderer) {
    // Shared mesh with a front-facing square at the center of the image.
    const auto mesh = std::make_shared<XOS::Nerion::Mesh>(XOS::Nerion::Geometry::Box());
    XOS::Nerion::Scene scene;
    scene.Add(mesh);
    XOS::Nerion::PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);

    // The RGBA bytes stay fixed while the texture format changes.
    const XOS::Nerion::Image texel{
        {1, 1},
        {128, 64, 255, 128}
    };
    mesh->material_.map_ = std::make_shared<const XOS::Nerion::Texture>(texel);
    const auto linear    = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {32, 32});
    ExpectPixel(linear, 16, 16, {64, 32, 128, 128});

    mesh->material_.map_ =
        std::make_shared<const XOS::Nerion::Texture>(texel, XOS::Nerion::TextureColorSpace::SRGB);
    const auto srgb = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {32, 32});
    ExpectPixel(srgb, 16, 16, {28, 7, 128, 128});
}

/**
 * @brief Check top-down UVs, wrap modes, split filters and linear-light sRGB mip generation.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestTextureSampling(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{32, 32};
    PerspectiveCamera   camera{90};
    camera.position_.Set(0, 0, 2);
    renderer.SetOutputTransform({});
    const auto sample = [&](const Image&      image,
                            TextureSampling   sampling,
                            Vec2              origin,
                            Vec2              range,
                            TextureColorSpace colorSpace = TextureColorSpace::LINEAR) {
        const auto texture = std::make_shared<const Texture>(image, colorSpace, sampling);
        const auto quad    = std::make_shared<const Geometry>(
            std::vector<Vertex>{
                { {-2, 2, 0},                                       origin},
                {{-2, -2, 0},            {origin.x_, origin.y_ + range.y_}},
                {  {2, 2, 0},            {origin.x_ + range.x_, origin.y_}},
                { {2, -2, 0}, {origin.x_ + range.x_, origin.y_ + range.y_}},
        },
            std::vector<std::uint32_t>{0, 1, 2, 2, 1, 3});
        Scene scene;
        scene.Add(std::make_shared<Mesh>(
            quad,
            MeshBasicMaterial{
                {1, 1, 1, 1},
                texture
        }));
        return renderer.RenderToImage(SceneView{scene, camera}, size);
    };

    const Image corners{
        {2, 2},
        {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255}
    };
    using enum TextureSampling::Filter;
    using enum TextureSampling::Wrap;
    TextureSampling sampling{.magnification_ = NEAREST, .minification_ = NEAREST};
    ExpectPixel(sample(corners, sampling, {1.25f, -0.25f}, {}), 16, 16, {0, 255, 0, 255});
    sampling.wrap_u_ = REPEAT;
    sampling.wrap_v_ = MIRRORED_REPEAT;
    ExpectPixel(sample(corners, sampling, {1.25f, -0.25f}, {}), 16, 16, {255, 0, 0, 255});
    sampling.wrap_u_ = MIRRORED_REPEAT;
    sampling.wrap_v_ = REPEAT;
    ExpectPixel(sample(corners, sampling, {1.25f, -0.25f}, {}), 16, 16, {255, 255, 255, 255});

    const Image stripe{
        {2, 1},
        {0, 0, 0, 255, 255, 0, 0, 255}
    };
    sampling.wrap_u_       = REPEAT;
    sampling.minification_ = LINEAR;
    // Magnification stays nearest. Minification averages two texels without enabling mipmaps.
    ExpectPixel(sample(stripe, sampling, {0.35f, 0.5f}, {}), 16, 16, {0, 0, 0, 255});
    ExpectPixel(sample(stripe, sampling, {0, 0.5f}, {32, 0}), 16, 16, {128, 0, 0, 255});

    // Large UV derivatives force the 1x1 mip. A gamma-space average would be about 55/255.
    Image checker{
        {64, 32},
        std::vector<std::uint8_t>(64 * 32 * 4, 255)
    };
    for (int y = 0; y < checker.size_.height_; ++y) {
        for (int x = 0; x < checker.size_.width_; ++x) {
            if ((x + y) % 2 == 0) {
                std::fill_n(checker.pixels_.data() + 4 * (y * checker.size_.width_ + x), 3, 0);
            }
        }
    }
    sampling.mipmap_ = TextureSampling::Mipmap::LINEAR;
    ExpectPixel(
        sample(checker, sampling, {}, {48, 48}, TextureColorSpace::SRGB),
        16,
        16,
        {128, 128, 128, 255},
        4);
}

/**
 * @brief Render the unlit comparison scene shared with the pinned Three.js reference.
 * @param renderer Device used for the offscreen RGBA8 capture.
 * @param colorSpace RGB encoding of the checkerboard texture.
 * @return Linear, opaque image with top-down rows.
 */
XOS::Nerion::Image RenderThreeReferenceScene(XOS::Nerion::Isolated& renderer, XOS::Nerion::TextureColorSpace colorSpace) {
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});

    // Render all three meshes with the same camera and color settings as three-reference.mjs.
    XOS::Nerion::Scene             scene;
    XOS::Nerion::PerspectiveCamera camera{48.0f, 0.1f, 50.0f};
    camera.position_.Set(2.8f, 2.0f, 5.2f);
    camera.LookAt(0, 0, 0);

    // Nonuniform scaling and rotation on a parent exercise the full transform chain.
    const auto group = std::make_shared<XOS::Nerion::Group>();
    group->position_.Set(-0.33f, 0.24f, 0.17f);
    group->rotation_.Set(0.23f, 0.42f, -0.12f);
    group->scale_.Set(0.9f, 1.12f, 0.9f);
    // An odd checker count is symmetric across the face orientations of both box builders.
    const auto checker = std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(1.45f, 1.40f, 1.10f),
        XOS::Nerion::MeshBasicMaterial{
            {0.28f, 0.75f, 0.95f, 1},
            XOS::Nerion::Texture::Checkerboard(5, 3, colorSpace)
    });
    checker->rotation_.Set(-0.14f, 0.18f, 0.08f);
    group->Add(checker);
    scene.Add(group);

    // Draw the overlapping back box after the foreground so the depth test decides visibility.
    const auto back = std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(1.45f, 1.08f, 0.92f),
        XOS::Nerion::MeshBasicMaterial{
            {0.74f, 0.31f, 0.16f, 1},
            {}
    });
    back->position_.Set(0.43f, 0.04f, -0.63f);
    back->rotation_.Set(0.08f, -0.32f, 0.06f);
    scene.Add(back);

    // The floor gives an asymmetric silhouette and a third opaque depth layer.
    const auto floor = std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(3.9f, 0.14f, 2.9f),
        XOS::Nerion::MeshBasicMaterial{
            {0.21f, 0.24f, 0.29f, 1},
            {}
    });
    floor->position_.Set(0, -0.72f, 0);
    floor->rotation_.y_ = 0.12f;
    scene.Add(floor);

    return renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {320, 240});
}

/**
 * @brief Capture a static unlit glTF asset with the same framing as the Three.js model fixture.
 * @param renderer Renderer instance used by the test or capture.
 * @param path Local filesystem path for this operation.
 * @return The test frame read back from the renderer.
 */
XOS::Nerion::Image RenderUnlitModel(XOS::Nerion::Isolated& renderer, const std::filesystem::path& path) {
    const auto asset  = XOS::Nerion::GLTFLoader{}.Load(path);
    const auto camera = XOS::Nerion::sample::FitModelCamera(*asset.scene_);
    XOS::Nerion::Scene scene;
    scene.Add(asset.scene_);
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    return renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {384, 384});
}

/**
 * @brief Write an optional opaque smoke-test image for comparison across backends.
 * @param image Image resource accessed by the operation.
 * @param path Local filesystem path for this operation.
 */
void WritePpm(const XOS::Nerion::Image& image, const std::filesystem::path& path) {
    // Binary output for the PPM header and RGB rows.
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << image.size_.width_ << ' ' << image.size_.height_ << "\n255\n";
    for (std::size_t offset = 0; offset < image.pixels_.size(); offset += 4) {
        file.write(reinterpret_cast<const char*>(image.pixels_.data() + offset), 3);
    }
    Expect(static_cast<bool>(file), "Writing the test image failed");
}

/**
 * @brief Capture the reference pose, lights and optional named target on Michelle or
 * RobotExpressive.
 * @param renderer Renderer instance used by the test or capture.
 * @param time Animation or sample time used in this operation.
 * @param model Model transform used to express results in the required coordinate space.
 * @param ibl Whether the test scene enables image-based lighting.
 * @param robot Whether to use the walking robot scene configuration.
 * @param morph Requested morph expression or pose in the test scene.
 * @param skinState Optional destination for the pose's GPU joint palette and mesh data.
 * @return The test frame read back from the renderer.
 */
XOS::Nerion::Image RenderCharacter(
    XOS::Nerion::Isolated&               renderer,
    const std::filesystem::path& model,
    float                        time,
    bool                         ibl,
    bool                         robot,
    std::string_view             morph,
    const std::filesystem::path& skinState) {
    const auto asset = XOS::Nerion::GLTFLoader{}.Load(model);
    const auto clip  = std::ranges::find_if(asset.animations_, [robot](const auto& animation) {
        return animation->name_ == (robot ? "Walking" : "SambaDance");
    });
    Expect(clip != asset.animations_.end(), "Character is missing the reference animation");
    XOS::Nerion::AnimationMixer mixer;
    mixer.ClipAction(*clip).Play();
    mixer.SetTime(time);
    if (!morph.empty()) {
        const auto set = [&](const auto& recurse, XOS::Nerion::Object3D& node) -> bool {
            bool found = false;
            if (auto* mesh = dynamic_cast<XOS::Nerion::Mesh*>(&node)) {
                if (const auto target = mesh->GetMorphTargetIndex(morph)) {
                    mesh->SetMorphWeight(*target, 1);
                    found = true;
                }
            }
            for (const auto& child : node.Children()) {
                found = recurse(recurse, *child) || found;
            }
            return found;
        };
        Expect(set(set, *asset.scene_), "Character is missing the named morph target");
    }
    XOS::Nerion::Scene scene;
    scene.Add(asset.scene_);
    if (ibl) {
        scene.environment_ = XOS::Nerion::Environment::Studio();
    }
    const auto key = std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{1, 0.9f, 0.77f, 1}, 2.8f);
    key->position_ = robot ? XOS::Nerion::Vec3{3, 5, 6} : XOS::Nerion::Vec3{2, 4, 5};
    scene.Add(key);
    const auto fill =
        std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{0.57f, 0.73f, 1, 1}, 0.55f);
    fill->position_.Set(-2, 3, 3);
    scene.Add(fill);
    scene.Add(std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{0.72f, 0.81f, 1, 1}, 0.8f));
    XOS::Nerion::PerspectiveCamera camera{45, 0.1f, 100};
    if (robot) {
        camera.position_.Set(-4, 3, 9);
        camera.LookAt(0, 1.9f, 0);
    } else {
        camera.position_.Set(0.85f, 1.55f, 3.4f);
        camera.LookAt(0, 0.88f, 0);
    }
    constexpr XOS::Nerion::PixelSize kSize{384, 384};
    if (!skinState.empty()) {
        XOS::Nerion::test::WriteSkinState(scene, camera, kSize, skinState);
    }
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    return renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, kSize);
}

/**
 * @brief Check intermediate weights, interrupted blends and exact return to the base face.
 * @param renderer Renderer instance used by the test or capture.
 * @param model Model transform used to express results in the required coordinate space.
 */
void VerifyFaceMorphShowcase(XOS::Nerion::Isolated& renderer, const std::filesystem::path& model) {
    using namespace XOS::Nerion;
    Scene                 scene;
    sample::MorphShowcase face{scene, model};
    const SceneView       view{scene, face.Camera()};
    const auto            render  = [&] { return renderer.RenderToImage(view, {320, 320}); };
    const auto            neutral = render();

    face.Select(sample::MorphShowcase::IndexOf("Angry"), 0);
    Expect(face.Update(0.225), "Face morph produced no intermediate weights");
    const auto halfAngry = render();
    Expect(halfAngry.pixels_ != neutral.pixels_, "Half-strength face morph rendered the base face");
    face.Select(sample::MorphShowcase::IndexOf("Surprised"), 0.225);
    Expect(!face.Update(0.225), "Retargeting the face changed weights before time advanced");
    Expect(render().pixels_ == halfAngry.pixels_, "The face jumped during a blend interruption");

    face.Update(1);
    const auto surprised = render();
    Expect(
        surprised.pixels_ != neutral.pixels_ && surprised.pixels_ != halfAngry.pixels_,
        "The transition did not reach the retargeted expression");
    face.Select(sample::MorphShowcase::IndexOf("Angry"), 1);
    face.Update(2);
    const auto angry = render();
    Expect(
        angry.pixels_ != surprised.pixels_ && angry.pixels_ != halfAngry.pixels_,
        "The full and partial anger poses were identical");
    face.Select(sample::MorphShowcase::IndexOf("Sad"), 2);
    face.Update(3);
    const auto sad = render();
    Expect(
        sad.pixels_ != angry.pixels_ && sad.pixels_ != neutral.pixels_,
        "The sadness target did not produce a distinct pose");
    face.Select(0, 3);
    Expect(face.Update(4), "Face morph did not release its final target");
    Expect(render().pixels_ == neutral.pixels_, "Face morph did not return to its base pixels");

    if (face.HasRecording()) {
        face.Select(sample::MorphShowcase::recorded_, 4);
        Expect(!face.Update(4), "Entering the recorded clip changed the current pose");
        Expect(face.Update(5), "The authored morph clip did not move the face");
        const auto first = render();
        Expect(face.Update(7), "The authored morph clip did not advance");
        const auto second = render();
        Expect(
            first.pixels_ != second.pixels_ && second.pixels_ != neutral.pixels_,
            "Distinct recorded samples rendered the same face");
        face.Select(0, 7);
        Expect(!face.Update(7), "Leaving the recorded clip changed the current pose");
        Expect(
            render().pixels_ == second.pixels_, "The face jumped when leaving the recorded clip");
        Expect(face.Update(8), "The recorded pose did not release its weights");
        Expect(render().pixels_ == neutral.pixels_, "Recorded weights persisted in the base pose");
    }
}

#if defined(NXR_HAS_SKIA)
/**
 * @brief Capture the same retained Skia layers and skinned scene as the native viewer.
 * @param time Animation or sample time used in this operation.
 * @param output Destination resource or buffer receiving the result.
 * @param isolated Isolated renderer used to load or capture the fixture.
 * @param model Model transform used to express results in the required coordinate space.
 */
void CaptureSambaShowcase(
    XOS::Nerion::Isolated&               isolated,
    const std::filesystem::path& model,
    float                        time,
    const std::filesystem::path& output) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{960, 640};
    constexpr Vec2      extent{960, 640};
    Scene               scene;
    AnimationMixer      mixer;
    const auto          camera = sample::ConfigureSamba(scene, mixer, model);
    isolated.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    isolated.SetPostEffects({PostEffect::FXAA});
    auto& stage     = isolated.CreateView<SkiaView>();
    auto& character = isolated.CreateView<SceneView>(scene, camera);
    auto& hud       = isolated.CreateView<SkiaView>();
    sample::LayoutSambaScene(character, extent);
    isolated.Draw(stage, [=](SkCanvas& canvas) { sample::PaintSambaStage(canvas, extent); }, size);
    isolated.Draw(hud, [=](SkCanvas& canvas) { sample::PaintSambaHud(canvas, extent); }, size);
    mixer.SetTime(time);
    isolated.UpdateView(character, size);
    if (output.extension() == ".png") {
        const auto base      = output.parent_path() / output.stem();
        const auto saveLayer = [&](const View& view, std::string_view suffix) {
            auto filename = base;
            filename += suffix;
            isolated.SavePng(view, filename);
        };
        isolated.SavePng(output);
        saveLayer(stage, "-Stage.png");
        saveLayer(character, "-Character.png");
        saveLayer(hud, "-HUD.png");
    } else {
        WritePpm(isolated.ComposeToImage(size), output);
    }
    isolated.Root().Clear();
}
#endif

/**
 * @brief Count pixels where the shadow pass visibly changes at least one RGB channel.
 * @param a First input for the check or comparison.
 * @param b Second input for the check or comparison.
 * @return The number of pixels that differ in the shadow comparison.
 */
std::size_t ShadowDifference(const XOS::Nerion::Image& a, const XOS::Nerion::Image& b) {
    std::size_t changed{};
    for (std::size_t i = 0; i < a.pixels_.size(); i += 4) {
        const auto delta = [&](std::size_t channel) {
            return std::abs(int(a.pixels_[i + channel]) - int(b.pixels_[i + channel]));
        };
        if (std::max({delta(0), delta(1), delta(2)}) > 4) {
            ++changed;
        }
        Expect(a.pixels_[i + 3] == b.pixels_[i + 3], "Shadow changed receiver coverage");
    }
    return changed;
}

/**
 * @brief Sum absolute channel differences to catch a material edit across an entire sample.
 * @param a First capture of the same fixture.
 * @param b Second capture with the same dimensions and color encoding.
 * @return Total byte difference across all four channels.
 */
std::size_t ImageByteDifference(const XOS::Nerion::Image& a, const XOS::Nerion::Image& b) {
    Expect(a.size_ == b.size_, "Material captures have different dimensions");
    std::size_t difference = 0;
    for (std::size_t byte = 0; byte < a.pixels_.size(); ++byte) {
        difference += std::abs(int(a.pixels_[byte]) - int(b.pixels_[byte]));
    }
    return difference;
}

/**
 * @brief Verify textured glTF clearcoat under punctual or environment lighting.
 * @param renderer Device used for the offscreen capture.
 * @param environment Whether to light the fixture with the studio panorama.
 * @return The original fixture image for comparison with Three.js.
 */
XOS::Nerion::Image TestClearcoat(XOS::Nerion::Isolated& renderer, bool environment) {
    using namespace XOS::Nerion;
    const auto path  = std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-clearcoat.gltf";
    auto       asset = GLTFLoader{}.Load(path);
    Scene      scene;
    scene.Add(std::move(asset.scene_));

    // Get the two coated materials so the test can exercise each authored slot independently.
    const auto coat = [&](std::string_view name) -> MeshStandardParameters& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing clearcoat fixture node");
        auto* mesh     = dynamic_cast<Mesh*>(node->Children().front().get());
        auto* material = mesh ? mesh->material_.Standard() : nullptr;
        Expect(
            material && material->clearcoat_ == 0.85f && material->clearcoat_roughness_ == 0.32f,
            "glTF clearcoat factors did not survive import");
        return *material;
    };
    auto&            uniform = coat("Coated");
    auto&            mapped  = coat("MappedCoat");
    const std::array mapSlots{
        &mapped.clearcoat_map_, &mapped.clearcoat_roughness_map_, &mapped.clearcoat_normal_map_};
    for (const auto* slot : mapSlots) {
        Expect(
            *slot && (*slot)->ColorSpace() == TextureColorSpace::LINEAR,
            "A clearcoat map was missing or interpreted as sRGB");
    }
    Expect(
        mapped.clearcoat_normal_scale_.x_ == 0.7f && mapped.clearcoat_normal_scale_.y_ == 0.7f,
        "glTF clearcoat normal scale did not survive import");
    Expect(
        uniform.clearcoat_normal_scale_.x_ == 1 && uniform.clearcoat_normal_scale_.y_ == 1,
        "Import changed the default scale for an unassigned clearcoat normal map");

    // Fix the view and exposure for the browser comparison. Render direct and IBL separately.
    if (environment) {
        scene.environment_ = Environment::Studio();
    } else {
        const auto light = std::make_shared<DirectionalLight>(Color{1, 0.82f, 0.68f, 1}, 2.8f);
        light->position_.Set(0.2f, 0.25f, 3);
        scene.Add(light);
    }
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    renderer.SetOutputTransform({});
    const SceneView view{scene, camera};
    const auto      capture = [&] { return renderer.RenderToImage(view, {360, 240}); };
    auto            image   = capture();

    // Removing any one map must change the visible clearcoat. Broad IBL spans many low-amplitude
    // pixels, so accumulate their RGB differences instead of imposing a per-pixel shadow cutoff.
    constexpr std::array mapErrors{
        "The clearcoat coverage map did not affect shading",
        "The clearcoat roughness map did not affect shading",
        "The clearcoat normal map did not affect shading",
    };
    for (std::size_t index = 0; index < mapSlots.size(); ++index) {
        auto*       slot       = mapSlots[index];
        const auto  map        = std::move(*slot);
        const auto  changed    = capture();
        std::size_t difference = 0;
        for (std::size_t byte = 0; byte < image.pixels_.size(); ++byte) {
            difference += std::abs(int(image.pixels_[byte]) - int(changed.pixels_[byte]));
        }
        Expect(difference > 256, mapErrors[index]);
        *slot = map;
    }

    // Occlusion affects indirect clearcoat but must not dim its punctual light.
    mapped.ao_map_ = std::make_shared<Texture>(Image{1, 1, {0, 0, 0, 255}});
    const auto occluded = capture();
    if (environment) {
        ExpectPixel(occluded, 288, 120, {0, 0, 0, 255});
    } else {
        Expect(
            occluded.pixels_ == image.pixels_, "Ambient occlusion dimmed direct clearcoat");
    }
    mapped.ao_map_.reset();

    uniform.clearcoat_ = 0;
    mapped.clearcoat_  = 0;
    const auto bare    = capture();
    Expect(ShadowDifference(image, bare) > 200, "Disabling clearcoat did not remove its lobe");
    ExpectPixel(bare, 180, 120, ReadPixel(bare, 72, 120));
    ExpectPixel(bare, 288, 120, ReadPixel(bare, 72, 120));
    return image;
}

/**
 * @brief Capture four anisotropy materials and verify both tangent sources and map inputs.
 * @param renderer Device used for the offscreen capture.
 * @param environment Select studio IBL instead of the punctual light.
 * @return Original fixture image for comparison with Three.js.
 */
XOS::Nerion::Image TestAnisotropy(XOS::Nerion::Isolated& renderer, bool environment) {
    using namespace XOS::Nerion;
    auto asset = GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-anisotropy.gltf");
    Scene scene;
    scene.Add(std::move(asset.scene_));
    const auto surface = [&](std::string_view name) -> MeshStandardParameters& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing anisotropy fixture node");
        auto* mesh     = dynamic_cast<Mesh*>(node->Children().front().get());
        auto* material = mesh ? mesh->material_.Standard() : nullptr;
        Expect(material, "Missing standard material in the anisotropy fixture");
        return *material;
    };
    auto& uniform = surface("UniformBrush");
    auto& mapped  = surface("MappedBrush");
    auto& derived = surface("NormalDerivedBrush");
    Expect(surface("Isotropic").anisotropy_ == 0 && uniform.anisotropy_ == 0.82f &&
               uniform.anisotropy_rotation_ == 0.55f && !uniform.anisotropy_map_,
           "The default or explicit anisotropy factors did not survive import");
    Expect(mapped.anisotropy_ == 0.82f && mapped.anisotropy_rotation_ == 0.35f &&
               mapped.anisotropy_map_ && mapped.anisotropy_map_->ColorSpace() == TextureColorSpace::LINEAR &&
               mapped.clearcoat_ > 0 && mapped.clearcoat_normal_map_ && derived.normal_map_,
           "The textured anisotropy or its normal and clearcoat layers did not survive import");
    const auto& coordinates = mapped.anisotropy_map_->Coordinates();
    Expect(coordinates.channel_ == 1 && coordinates.scale_.x_ == 0.88f && coordinates.offset_.y_ == 0.1f,
           "Anisotropy did not preserve the extension's UV channel override and transform");

    if (environment) {
        scene.environment_ = Environment::Studio();
    } else {
        const auto light = std::make_shared<DirectionalLight>(Color{1, 0.86f, 0.72f, 1}, 2.1f);
        light->position_.Set(0.4f, 0.25f, 3);
        scene.Add(light);
    }
    OrthographicCamera camera{-4, 4, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    renderer.SetOutputTransform({});
    const SceneView view{scene, camera};
    const auto      capture = [&] { return renderer.RenderToImage(view, {480, 240}); };
    auto image = capture();

    // Each edit changes one input. Both lighting modes must react to rotation and UV routing.
    const float rotation = uniform.anisotropy_rotation_;
    uniform.anisotropy_rotation_ += 1.5707963f;
    Expect(ImageByteDifference(image, capture()) > 2048, "Rotating anisotropy did not move the highlight");
    uniform.anisotropy_rotation_ = rotation;

    const auto authoredMap = mapped.anisotropy_map_;
    mapped.anisotropy_map_ = Texture::ImageSource(authoredMap);
    Expect(ImageByteDifference(image, capture()) > 2048, "Anisotropy ignored the authored UV transform");
    mapped.anisotropy_map_ = authoredMap;

    const float derivedStrength = derived.anisotropy_;
    derived.anisotropy_ = 0;
    Expect(ImageByteDifference(image, capture()) > 2048, "Anisotropy ignored a UV-derived tangent frame");
    derived.anisotropy_ = derivedStrength;

    // Blue zero suppresses the lobe even on a scaled derivative chart. The map stays bound so
    // GLES and Vulkan still exercise the uniform-buffer lookup for both material layers.
    const auto zeroMap = std::make_shared<Texture>(Image{1, 1, {255, 128, 0, 255}});
    mapped.anisotropy_map_  = zeroMap;
    derived.anisotropy_map_ = zeroMap;
    const auto zeroBlue = capture();
    mapped.anisotropy_  = 0;
    derived.anisotropy_ = 0;
    const auto disabled = capture();
    Expect(ImageByteDifference(image, disabled) > 2048, "The mapped anisotropy did not affect shading");
    Expect(std::ranges::equal(zeroBlue.pixels_, disabled.pixels_, [](auto a, auto b) {
               return std::abs(int(a) - int(b)) <= 2;
           }), "Blue zero or the mapped BRDF lookup changed isotropic shading");
    mapped.anisotropy_map_.reset();
    derived.anisotropy_map_.reset();
    Expect(disabled.pixels_ == capture().pixels_, "Strength zero still sampled the direction map");
    return image;
}

/**
 * @brief Verify direct and indirect thin-film shading, independent maps and packed sampling.
 * @param renderer Device used for the offscreen capture.
 * @param environment Select studio IBL instead of the punctual light.
 * @return Original fixture image for comparison with the pinned browser.
 */
XOS::Nerion::Image TestIridescence(XOS::Nerion::Isolated& renderer, bool environment) {
    using namespace XOS::Nerion;
    auto asset = GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-iridescence.gltf");
    Scene scene;
    scene.Add(std::move(asset.scene_));
    const auto surface = [&](std::string_view name) -> MeshStandardParameters& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing iridescence fixture node");
        auto* mesh     = dynamic_cast<Mesh*>(node->Children().front().get());
        auto* material = mesh ? mesh->material_.Standard() : nullptr;
        Expect(material, "Missing standard material in the iridescence fixture");
        return *material;
    };
    auto& uniform = surface("UniformFilm");
    auto& mapped  = surface("IndependentFilmMaps");
    auto& shared  = surface("SharedFilmImage");
    Expect(uniform.iridescence_ == 0.96f && uniform.iridescence_ior_ == 1.53f &&
               uniform.iridescence_thickness_min_ == 100 && uniform.iridescence_thickness_max_ == 290,
           "The authored iridescence settings or glTF defaults did not survive import");
    Expect(mapped.iridescence_map_ && mapped.iridescence_thickness_map_ && mapped.anisotropy_map_ &&
               mapped.clearcoat_normal_map_ && mapped.iridescence_thickness_min_ == 58 &&
               mapped.iridescence_thickness_max_ == 680 &&
               mapped.iridescence_map_->ColorSpace() == TextureColorSpace::LINEAR &&
               mapped.iridescence_thickness_map_->ColorSpace() == TextureColorSpace::LINEAR,
           "The film's scalar maps or the stacked clearcoat and anisotropy layers were lost");
    Expect(mapped.iridescence_map_->Coordinates().channel_ == 1 &&
               mapped.iridescence_thickness_map_->Coordinates().channel_ == 2,
           "Iridescence factor and thickness did not preserve independent UV sets");

    if (environment) {
        scene.environment_ = Environment::Studio();
    } else {
        auto sun = std::make_shared<DirectionalLight>(Color{1, 0.91f, 0.82f, 1}, 2.4f);
        sun->position_.Set(0.35f, 0.24f, 3);
        scene.Add(std::move(sun));
    }
    OrthographicCamera camera{-4, 4, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    renderer.SetOutputTransform({});
    const SceneView view{scene, camera};
    const auto      capture = [&] { return renderer.RenderToImage(view, {480, 240}); };
    auto image = capture();

    // Each authored knob or map must visibly change the same image in both lighting modes.
    uniform.iridescence_ior_ = 1.08f;
    Expect(ImageByteDifference(image, capture()) > 2048, "Thin-film IOR did not change the interference colors");
    uniform.iridescence_ior_ = 1.53f;
    const auto coverage = std::move(mapped.iridescence_map_);
    Expect(ImageByteDifference(image, capture()) > 2048, "The red film-coverage map did not affect shading");
    mapped.iridescence_map_ = coverage;
    const auto thickness = std::move(mapped.iridescence_thickness_map_);
    Expect(ImageByteDifference(image, capture()) > 2048, "The green film-thickness map did not affect shading");
    mapped.iridescence_thickness_map_ = thickness;
    // Green zero may select the thick end of a decreasing range, even if green one is zero.
    mapped.iridescence_thickness_min_ = 680;
    mapped.iridescence_thickness_max_ = 0;
    const auto reversed = capture();
    mapped.iridescence_ = 0;
    Expect(ImageByteDifference(reversed, capture()) > 2048, "A decreasing range ending at zero disabled the film");
    mapped.iridescence_ = 0.94f;
    mapped.iridescence_thickness_min_ = 58;
    mapped.iridescence_thickness_max_ = 680;

    const auto source = Texture::ImageSource(shared.iridescence_map_);
    Expect(source == Texture::ImageSource(shared.iridescence_thickness_map_),
           "The shared-source control does not exercise a direct texture binding");
    const auto comparePacked = [&](const std::shared_ptr<const Texture>& texture,
                                   TextureCoordinates coverageUv,
                                   TextureCoordinates thicknessUv) {
        shared.iridescence_map_ = Texture::WithCoordinates(texture, coverageUv);
        shared.iridescence_thickness_map_ = Texture::WithCoordinates(texture, thicknessUv);
        const auto direct = capture();
        // A separate owner changes only the binding path, not the image, UVs or sampler.
        const auto twin = std::make_shared<Texture>(texture->GetImage(), texture->ColorSpace(), texture->Sampling());
        shared.iridescence_thickness_map_ = Texture::WithCoordinates(twin, thicknessUv);
        const auto packed = capture();
        // Match the browser comparator's per-region tolerance. Hardware texture interpolation
        // and mip generation can round differently before thin-film interference amplifies it.
        unsigned difference = 0;
        unsigned outliers = 0;
        for (int y = 69; y < 171; ++y) {
            for (int x = 360; x < 444; ++x) {
                const auto a = ReadPixel(direct, x, y);
                const auto b = ReadPixel(packed, x, y);
                unsigned error = 0;
                for (unsigned c = 0; c < 3; ++c) {
                    const auto channel = unsigned(std::abs(a[c] - b[c]));
                    error = std::max(error, channel);
                    difference += channel;
                }
                outliers += error > 8;
            }
        }
        constexpr unsigned pixels = 84 * 102;
        if (difference > 0.35 * 3 * pixels || outliers > 0.005 * pixels) {
            throw std::runtime_error("Packed film maps exceeded the native pixel tolerance in mip mode " +
                                     std::to_string(int(texture->Sampling().mipmap_)) + " (RGB sum " +
                                     std::to_string(difference) + ", outliers " + std::to_string(outliers) + ")");
        }
    };
    comparePacked(source, shared.iridescence_map_->Coordinates(), shared.iridescence_thickness_map_->Coordinates());
    if (!environment) {
        Image pattern{{129, 67}, std::vector<std::uint8_t>(129 * 67 * 4, 255)};
        for (int y = 0; y < 67; ++y) {
            for (int x = 0; x < 129; ++x) {
                const auto offset = std::size_t(y * 129 + x) * 4;
                pattern.pixels_[offset] = std::uint8_t(48 + (x * 12 + y * 5) % 192);
                pattern.pixels_[offset + 1] = std::uint8_t(60 + (x * 7 + y * 9) % 190);
            }
        }
        TextureSampling sampler;
        sampler.wrap_u_ = TextureSampling::Wrap::REPEAT;
        sampler.wrap_v_ = TextureSampling::Wrap::MIRRORED_REPEAT;
        // Large transformed UVs minify both independently sized axes across several mip levels.
        const TextureCoordinates factorUv{1, {0.19f, -0.32f}, {5.13f, 3.8f}, 0};
        const TextureCoordinates thicknessUv{2, {-0.27f, 0.4f}, {3.51f, 4.7f}, 0};
        for (auto mip : {TextureSampling::Mipmap::NEAREST, TextureSampling::Mipmap::LINEAR}) {
            sampler.mipmap_ = mip;
            sampler.minification_ = mip == TextureSampling::Mipmap::NEAREST
                                        ? TextureSampling::Filter::NEAREST : TextureSampling::Filter::LINEAR;
            comparePacked(std::make_shared<Texture>(pattern, TextureColorSpace::LINEAR, sampler),
                          factorUv, thicknessUv);
        }
    }
    shared.iridescence_thickness_min_ = 0;
    shared.iridescence_thickness_map_ = std::make_shared<Texture>(Image{1, 1, {255, 0, 0, 255}});
    const auto noThickness = capture();
    shared.iridescence_ = 0;
    const auto bare = capture();
    Expect(std::ranges::equal(noThickness.pixels_, bare.pixels_, [](auto a, auto b) {
               return std::abs(int(a) - int(b)) <= 2;
           }), "A zero-thickness film changed the substrate color");
    return image;
}

/**
 * @brief Verify glTF fabric color, roughness, layer stacking and source sharing.
 * @param renderer Device used for the offscreen capture.
 * @param environment Select studio lighting instead of a grazing directional source.
 * @return The authored swatch frame for comparison with Three.js.
 */
XOS::Nerion::Image TestSheen(XOS::Nerion::Isolated& renderer, bool environment) {
    using namespace XOS::Nerion;
    auto asset = GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-sheen.gltf");
    Scene scene;
    scene.Add(std::move(asset.scene_));
    const auto surface = [&](std::string_view name) -> MeshStandardParameters& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing fabric fixture node");
        auto* mesh = dynamic_cast<Mesh*>(node->Children().front().get());
        auto* material = mesh ? mesh->material_.Standard() : nullptr;
        Expect(material, "Missing standard material in the fabric fixture");
        return *material;
    };
    auto& bare = surface("PlainVelvet");
    auto& uniform = surface("UniformVelvet");
    auto& stacked = surface("LayeredVelvet");
    auto& shared = surface("SharedVelvetImage");
    Expect(bare.sheen_color_.r_ == 0 && bare.sheen_roughness_ == 0 &&
               uniform.sheen_color_.r_ == 0.85f && uniform.sheen_roughness_ == 0.61f,
           "Sheen defaults or authored factors were lost on glTF import");
    Expect(stacked.sheen_color_map_ && stacked.sheen_roughness_map_ && stacked.anisotropy_map_ &&
               stacked.iridescence_map_ && stacked.iridescence_thickness_map_ && stacked.clearcoat_map_,
           "The fabric fixture did not retain all five PBR data maps and the clearcoat");
    Expect(stacked.sheen_color_map_->ColorSpace() == TextureColorSpace::SRGB &&
               stacked.sheen_roughness_map_->ColorSpace() == TextureColorSpace::LINEAR &&
               stacked.sheen_color_map_->Coordinates().channel_ == 1 &&
               stacked.sheen_roughness_map_->Coordinates().channel_ == 2,
           "Sheen did not retain the authored transfer functions and independent UVs");
    const auto source = Texture::ImageSource(shared.sheen_color_map_);
    Expect(source && source == Texture::ImageSource(shared.sheen_roughness_map_),
           "Color and roughness did not reuse the authored RGBA texture");

    if (environment) {
        scene.environment_ = Environment::Studio();
    } else {
        auto light = std::make_shared<DirectionalLight>(Color{1, 0.88f, 0.78f, 1}, 2.6f);
        light->position_.Set(0.18f, 2.5f, 1.1f);
        scene.Add(std::move(light));
    }
    OrthographicCamera camera{-4, 4, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    renderer.SetOutputTransform({});
    const SceneView view{scene, camera};
    const auto capture = [&] { return renderer.RenderToImage(view, {480, 240}); };
    auto image = capture();

    uniform.sheen_roughness_ = 0.26f;
    Expect(ImageByteDifference(image, capture()) > 1200, "Fabric roughness did not change the fiber lobe");
    uniform.sheen_roughness_ = 0.61f;

    // Only the alpha lane drives roughness. Change RGB while keeping each source alpha byte.
    const auto roughness = stacked.sheen_roughness_map_;
    auto altered = roughness->GetImage();
    for (std::size_t byte = 0; byte < altered.pixels_.size(); byte += 4) {
        altered.pixels_[byte] = 0;
        altered.pixels_[byte + 1] = 255;
        altered.pixels_[byte + 2] = 0;
    }
    const auto alternate = std::make_shared<Texture>(std::move(altered), roughness->ColorSpace(), roughness->Sampling());
    stacked.sheen_roughness_map_ = Texture::WithCoordinates(alternate, roughness->Coordinates());
    Expect(image.pixels_ == capture().pixels_, "Sheen roughness was sampled from RGB instead of alpha");
    stacked.sheen_roughness_map_.reset();
    Expect(ImageByteDifference(image, capture()) > 1200, "The alpha roughness map did not affect shading");
    stacked.sheen_roughness_map_ = roughness;

    const auto color = std::move(stacked.sheen_color_map_);
    Expect(ImageByteDifference(image, capture()) > 1200, "The sRGB fabric color map did not affect shading");
    stacked.sheen_color_map_ = color;

    // Independent image owners force packed sRGB decoding while retaining the source bytes.
    const auto sharedRoughness = shared.sheen_roughness_map_;
    const auto twin = std::make_shared<Texture>(source->GetImage(), source->ColorSpace(), source->Sampling());
    shared.sheen_roughness_map_ = Texture::WithCoordinates(twin, sharedRoughness->Coordinates());
    const auto packed = capture();
    Expect(std::ranges::equal(image.pixels_, packed.pixels_, [](auto a, auto b) {
               return std::abs(int(a) - int(b)) <= 2;
           }), "Decoding sRGB in a packed sheen map did not match the hardware sampler");
    shared.sheen_roughness_map_ = sharedRoughness;

    stacked.ao_map_ = std::make_shared<Texture>(Image{1, 1, {0, 0, 0, 255}});
    const auto occluded = capture();
    if (environment) {
        ExpectPixel(occluded, 294, 120, {0, 0, 0, 255});
    } else {
        Expect(occluded.pixels_ == image.pixels_, "Ambient occlusion dimmed punctual fiber reflection");
    }
    stacked.ao_map_.reset();
    stacked.sheen_color_ = {0, 0, 0, 1};
    const auto withoutSheen = capture();
    Expect(ImageByteDifference(image, withoutSheen) > 1200, "Disabling the fiber layer did not alter the image");
    stacked.sheen_color_map_.reset();
    stacked.sheen_roughness_map_.reset();
    Expect(withoutSheen.pixels_ == capture().pixels_, "Disabled sheen changed the remaining material layers");
    return image;
}

/**
 * @brief Verify imported diffuse roughness and bump maps under direct light or studio IBL.
 * @param renderer Device used for offscreen color and depth checks.
 * @param environment Use studio lighting instead of the grazing directional source.
 * @param binary Load the GLB copy with the same material and texture bytes.
 * @return The authored color frame before mutating any material parameters.
 */
XOS::Nerion::Image TestGltfRoughDiffuse(XOS::Nerion::Isolated& renderer, bool environment, bool binary = false) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-rough-diffuse.glb" : "gltf-rough-diffuse.gltf");
    auto  asset = GLTFLoader{}.Load(path, GLTFLoader::TextureTransformConvention::THREE_JS_R187);
    Scene scene;
    scene.Add(std::move(asset.scene_));
    // Resolve the mutable instance parameters to test each input against the same geometry.
    const auto surface = [&](std::string_view name) -> MeshStandardParameters& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing glTF surface fixture node");
        auto* primitive = dynamic_cast<Mesh*>(node->Children().front().get());
        auto* material  = primitive ? primitive->material_.Standard() : nullptr;
        Expect(material, "glTF surface did not load with PBR parameters");
        return *material;
    };
    auto& laminate = surface("Lambert");
    auto& rough    = surface("RoughDiffuse");
    auto& mapped   = surface("MappedDiffuse");
    auto& height   = surface("Height");
    auto& combined = surface("Combined");
    auto& atlas    = surface("CombinedAtlas");
    Expect(
        laminate.diffuse_roughness_ == 0 && rough.diffuse_roughness_ == 1 &&
            rough.roughness_ == 0.68f && height.bump_scale_ == 1 && height.bump_map_,
        "glTF rough diffuse or bump lost a factor or changed the GGX roughness");
    Expect(
        mapped.diffuse_roughness_map_ && combined.bump_map_ && combined.diffuse_roughness_map_ &&
            combined.bump_scale_ == 2.4f && atlas.sheen_color_map_ && atlas.sheen_roughness_map_,
        "The glTF materials lost one of their independent data maps");
    const auto& roughUv = combined.diffuse_roughness_map_->Coordinates();
    const auto& bumpUv  = combined.bump_map_->Coordinates();
    Expect(
        roughUv.channel_ == 2 && roughUv.rotation_ == -0.35f && roughUv.offset_.x_ == 0.19f &&
            bumpUv.channel_ == 1 && bumpUv.rotation_ == 0.25f && bumpUv.scale_.x_ == 1.2f &&
            combined.bump_map_->ColorSpace() == TextureColorSpace::LINEAR &&
            combined.diffuse_roughness_map_->ColorSpace() == TextureColorSpace::LINEAR,
        "The extension textures lost their linear sampling or independent UV transforms");
    Expect(
        Texture::ImageSource(combined.bump_map_) ==
                Texture::ImageSource(combined.diffuse_roughness_map_) &&
            Texture::ImageSource(mapped.diffuse_roughness_map_) ==
                Texture::ImageSource(combined.bump_map_),
        "Texture roles with different transforms did not reuse the same decoded image");

    if (environment) {
        scene.environment_ = Environment::Studio();
    } else {
        auto light = std::make_shared<DirectionalLight>(Color{1, 0.88f, 0.78f, 1}, 2.6f);
        light->position_.Set(2.2f, 0.65f, 1.4f);
        scene.Add(std::move(light));
    }
    constexpr PixelSize kSize{480, 240};
    OrthographicCamera  camera{-4, 4, 2, -2, 0.1f, 20};
    SceneView           view{scene, camera};
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    const auto capture = [&] { return renderer.RenderToImage(view, kSize); };
    auto       image   = capture();

    // The scalar model, texture modulation and finite-difference heights all move the color.
    rough.diffuse_roughness_ = 0;
    Expect(ImageByteDifference(image, capture()) > 1200, "EON did not change the Lambert result");
    rough.diffuse_roughness_ = 1;
    const auto originalMap   = std::move(atlas.diffuse_roughness_map_);
    Expect(
        ImageByteDifference(image, capture()) > 1200, "The packed rough diffuse map had no effect");
    auto heightImage = originalMap->GetImage();
    for (std::size_t byte = 0; byte < heightImage.pixels_.size(); byte += 4) {
        // Changing the other three lanes must preserve the height used by EON.
        heightImage.pixels_[byte + 1] = 101;
        heightImage.pixels_[byte + 2] = 235;
        heightImage.pixels_[byte + 3] = 127;
    }
    const auto alternate = std::make_shared<Texture>(
        std::move(heightImage), TextureColorSpace::LINEAR, originalMap->Sampling());
    atlas.diffuse_roughness_map_ = Texture::WithCoordinates(alternate, originalMap->Coordinates());
    Expect(capture().pixels_ == image.pixels_, "EON roughness sampled a channel other than red");
    atlas.diffuse_roughness_map_ = originalMap;
    combined.bump_scale_         = 0;
    Expect(
        ImageByteDifference(image, capture()) > 1200, "Bump scale did not alter the mapped normal");

    // Height gradients perturb lighting only. Both variants retain exactly the same raster depth.
    view.SetDepthVisualization(true);
    const auto depth     = capture();
    combined.bump_scale_ = 2.4f;
    Expect(capture().pixels_ == depth.pixels_, "Bump mapping changed vertex or raster depth");

    // r187 gives a supplied normal map priority over the bump map for their shared surface.
    view.SetDepthVisualization(false);
    combined.normal_map_ = std::make_shared<Texture>(Image{1, 1, {165, 123, 246, 255}});
    const auto normalMapped = capture();
    Expect(ImageByteDifference(image, normalMapped) > 1200, "The normal map did not replace bump");
    combined.bump_scale_ = 0;
    Expect(
        capture().pixels_ == normalMapped.pixels_, "Bump was applied over a supplied normal map");

    /*
     * MeshNormalMaterial uses its own fragment entry point. Verify that its
     * output also displays the height gradients without a light contribution.
     */
    MeshNormalMaterial normalGuide;
    normalGuide.bump_map_    = combined.bump_map_;
    normalGuide.bump_scale_  = 2.4f;
    scene.override_material_ = std::make_shared<const MeshMaterial>(normalGuide);
    const auto bumpedNormals = capture();
    normalGuide.bump_map_.reset();
    scene.override_material_ = std::make_shared<const MeshMaterial>(normalGuide);
    Expect(
        ImageByteDifference(bumpedNormals, capture()) > 1200,
        "MeshNormalMaterial did not display its bump gradients");
    return image;
}

/**
 * @brief Verify glTF dispersion and compare each spectral channel with a single-IOR capture.
 * @param renderer Device used for the offscreen capture.
 * @param disabled Return the control frame with all four authored dispersion values disabled.
 * @return Opaque-backdrop fixture frame for comparison with the pinned browser.
 */
XOS::Nerion::Image TestDispersion(XOS::Nerion::Isolated& renderer, bool disabled) {
    using namespace XOS::Nerion;
    auto asset = GLTFLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-dispersion.gltf");
    Scene scene;
    scene.Add(std::move(asset.scene_));
    const auto mesh = [&](std::string_view name) -> Mesh& {
        auto* node = scene.GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "Missing node in the dispersion fixture");
        auto* primitive = dynamic_cast<Mesh*>(node->Children().front().get());
        Expect(primitive, "Missing mesh in the dispersion fixture");
        return *primitive;
    };
    const std::array materials{
        mesh("OrdinaryGlass").material_.Standard(), mesh("SplitGlass").material_.Standard(),
        mesh("FrostedSpectrum").material_.Standard(), mesh("LayeredSpectrum").material_.Standard()};
    constexpr std::array strengths{0.0f, 5.5f, 8.0f, 4.0f};
    for (std::size_t index = 0; index < materials.size(); ++index) {
        Expect(materials[index] && materials[index]->dispersion_ == strengths[index],
               "glTF dispersion did not preserve the default or authored factor");
    }
    const auto& layered = *materials.back();
    Expect(layered.clearcoat_ == 0.77f && layered.transmission_map_ && layered.thickness_map_ &&
               layered.thickness_map_->Coordinates().channel_ == 1,
           "Dispersion displaced a coating, transmission map or thickness UV binding");

    scene.environment_ = Environment::Studio();
    // At this field of view the image plane covers eight by four units at world Z zero.
    PerspectiveCamera camera{28.072486f, 0.1f, 20};
    camera.position_.z_ = 8;
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    // WebGLRenderer captures transmission in a half-float linear texture when supported.
    renderer.SetOutputTransform({.linear_hdr_ = true});
    const SceneView view{scene, camera};
    const auto capture = [&] { return renderer.RenderToImage(view, {480, 240}); };
    auto authored = capture();
    for (auto* material : materials) {
        material->dispersion_ = 0;
    }
    auto control = capture();
    Expect(ShadowDifference(authored, control) > 1000, "Dispersion did not separate the striped backdrop");
    for (std::size_t index = 0; index < materials.size(); ++index) {
        materials[index]->dispersion_ = strengths[index];
    }
    // Exercise the normalized-byte backdrop separately through the ordinary default path.
    renderer.SetOutputTransform({});

    auto& glass = *materials[1];
    // The fixture's split pane has no reflection or diffuse term. Separate conventional
    // panes with the same geometry provide independent red, green and blue ray results.
    const auto compareRays = [&](const SceneView& opticalView, float strength, bool transparent) {
        const auto trace = [&] { return renderer.RenderToImage(opticalView, {480, 240}); };
        const float center = glass.ior_;
        const float offset = (center - 1) * 0.025f * strength;
        const std::array indices{std::max(1.0f, center - offset), center, center + offset};
        glass.dispersion_ = strength;
        const auto split = trace();
        glass.dispersion_ = 0;
        std::array<Image, 3> channels;
        for (std::size_t channel = 0; channel < channels.size(); ++channel) {
            glass.ior_ = indices[channel];
            channels[channel] = trace();
        }
        glass.ior_ = center;

        unsigned mixedCoverage = 0;
        for (int y = 72; y < 168; ++y) {
            for (int x = 147; x < 225; ++x) {
                const auto actual = ReadPixel(split, x, y);
                int coverage = 0;
                for (unsigned channel = 0; channel < channels.size(); ++channel) {
                    const auto expected = ReadPixel(channels[channel], x, y);
                    Expect(std::abs(actual[channel] - expected[channel]) <= 2,
                           "A spectral ray did not match its independently refracted and attenuated channel");
                    coverage += expected[3];
                }
                Expect(std::abs(3 * actual[3] - coverage) <= 6,
                       "Dispersion did not average the backdrop coverage along its three rays");
                mixedCoverage += actual[3] > 2 && actual[3] < 253;
            }
        }
        if (transparent) {
            Expect(mixedCoverage > 300, "The spectral coverage fixture did not straddle cutout edges");
        }
    };
    compareRays(view, strengths[1], false);

    // At large dispersion the reference red channel would fall below one. Clamp before trace.
    compareRays(view, 80.0f, false);
    glass.ior_ = 1.0f;
    const auto unitIor = capture();
    glass.dispersion_ = strengths[1];
    Expect(unitIor.pixels_ == capture().pixels_, "A unit refractive index still dispersed the backdrop");
    glass.ior_ = 1.42f;

    // Cut holes in the original opaque target so the three rays sample different alpha values.
    auto& backdrop = mesh("StripeBackdrop").material_;
    const auto source = backdrop.map_;
    Expect(bool(source), "Missing cutout source texture in the dispersion fixture");
    auto mask = source->GetImage();
    for (std::size_t byte = 0; byte < mask.pixels_.size(); byte += 4) {
        mask.pixels_[byte + 3] = mask.pixels_[byte] < 100 ? 0 : 255;
    }
    backdrop.map_ = std::make_shared<Texture>(std::move(mask), source->ColorSpace(), source->Sampling());
    backdrop.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    backdrop.unlit_.alpha_cutoff_ = 0.5f;
    renderer.SetClearColor({0, 0, 0, 0});
    glass.attenuation_color_ = {1, 1, 1, 1};
    OrthographicCamera parallel{-4, 4, 2, -2, 0.1f, 20};
    parallel.position_.z_ = 4;
    const SceneView parallelView{scene, parallel};
    compareRays(parallelView, strengths[1], true);
    renderer.SetClearColor({0.025f, 0.025f, 0.025f, 1});
    if (disabled) {
        return control;
    }
    return authored;
}

/**
 * @brief Compare native deformation with an independently baked vertex frame and shadow.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestMorphRaster(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const std::vector<Vertex> base{
        {{-0.45f, -0.45f, 0}, {0, 1}, {0, 0, 1}, {1, 0, 0}, 1},
        { {0.45f, -0.45f, 0}, {1, 1}, {0, 0, 1}, {1, 0, 0}, 1},
        { {-0.45f, 0.45f, 0}, {0, 0}, {0, 0, 1}, {1, 0, 0}, 1},
        {  {0.45f, 0.45f, 0}, {1, 0}, {0, 0, 1}, {1, 0, 0}, 1},
    };
    const std::vector<std::uint32_t> indices{0, 1, 2, 2, 1, 3};
    MorphTarget                      target;
    target.positions_.assign(base.size(), {0.43f, 0, 0});
    target.normals_.assign(base.size(), {0.28f, 0.1f, -0.16f});
    target.tangents_.assign(base.size(), {-0.15f, 0.36f, 0.13f});
    // The unused matrix in lane one still has to be addressable by the shader.
    const SkinVertex rigid{
        {0, 1, 0, 0},
        {1, 0, 0, 0}
    };
    const auto geometry = std::make_shared<Geometry>(
        std::vector{base},
        std::vector{indices},
        std::vector<SkinVertex>(base.size(), rigid),
        std::vector{target});
    // Rotate the local X displacements into world Y. Skinning before morphing fails this test.
    const auto      joint    = std::make_shared<Group>();
    constexpr float halfRoot = 0.7071067811865475f;
    joint->quaternion_       = std::array{0.0f, 0.0f, halfRoot, halfRoot};
    auto skin                = std::make_shared<Skin>();
    skin->joints_.emplace_back(joint);
    skin->inverse_bind_.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    skin->joints_.emplace_back(joint);
    skin->inverse_bind_.push_back(skin->inverse_bind_.front());
    auto baked = base;
    for (auto& vertex : baked) {
        vertex.position_ = {-vertex.position_.y_, vertex.position_.x_ + 0.43f, 0};
        vertex.normal_   = {-0.1f, 0.28f, 0.84f};
        vertex.tangent_  = {-0.36f, 0.85f, 0.13f};
    }
    const auto bakedGeometry = std::make_shared<Geometry>(std::move(baked), std::vector{indices});
    const auto deformed      = std::make_shared<Mesh>(geometry);
    const auto reference     = std::make_shared<Mesh>(bakedGeometry);
    deformed->skin_          = skin;
    deformed->SetMorphWeight(0, 1.0f);
    Scene scene;
    scene.Add(joint);
    scene.Add(deformed);
    scene.Add(reference);
    PerspectiveCamera camera{40};
    camera.position_.Set(0, 0.65f, 3.2f);
    camera.LookAt(0, 0, 0);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    const SceneView view{scene, camera};
    const auto      render = [&](bool animated) {
        deformed->visible_  = animated;
        reference->visible_ = !animated;
        return renderer.RenderToImage(view, {128, 128});
    };
    const auto white          = render(true);
    const auto map            = Texture::Checkerboard(5, 2, TextureColorSpace::SRGB);
    deformed->material_.map_  = map;
    reference->material_.map_ = map;
    const auto active         = render(true);
    Expect(ShadowDifference(white, active) > 300, "Textured deformation ignored its albedo map");
    Expect(
        ShadowDifference(active, render(false)) <= 2,
        "Textured morph did not match morph-before-skin geometry");
#if defined(NXR_HAS_SKIA)
    if (renderer.SupportsSkia()) {
        // Verify the virtual GLES handoff also restores animated vertex resources.
        deformed->visible_  = true;
        reference->visible_ = false;
        ViewGroup root;
        root.Add(SceneView{scene, camera});
        auto& hud = root.Add(SkiaView{[](SkCanvas& canvas) { canvas.drawColor(SK_ColorGREEN); }});
        hud.SetBounds({2, 2, 7, 8});
        const auto composed = renderer.RenderToImage(root, {128, 128});
        ExpectPixel(composed, 4, 4, {0, 255, 0, 255});
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 128; ++x) {
                if (!(x >= 2 && x < 9 && y >= 2 && y < 10)) {
                    Expect(
                        ReadPixel(composed, x, y) == ReadPixel(active, x, y),
                        "Skia changed a pixel outside its bounds or affected deformation");
                }
            }
        }
    }
#endif
    deformed->SetMorphWeight(0, 0);
    Expect(ShadowDifference(active, render(true)) > 200, "Morph did not move the skinned mesh");
    deformed->SetMorphWeight(0, 1);
    // A tangent-space normal map makes incorrect normal and tangent morphing visible.
    MeshStandardMaterial lit;
    lit.color_      = {0.8f, 0.55f, 0.35f, 1};
    lit.normal_map_ = std::make_shared<Texture>(
        Image{
            {1, 1},
            {196, 141, 237, 255}
    },
        TextureColorSpace::LINEAR);
    lit.double_sided_      = true;
    deformed->material_    = lit;
    reference->material_   = lit;
    deformed->cast_shadow_ = reference->cast_shadow_ = true;
    const auto light                                 = std::make_shared<DirectionalLight>();
    light->position_.Set(2, 4, 4);
    light->cast_shadow_   = true;
    light->shadow_extent_ = 3;
    light->shadow_.bias_  = -0.0005f;
    scene.Add(light);
    const auto floor    = std::make_shared<Mesh>(Geometry::Box(4, 0.1f, 4), MeshStandardMaterial{});
    floor->position_.y_ = -0.65f;
    floor->receive_shadow_ = true;
    scene.Add(floor);
    scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 0.1f));
    scene.shadows_enabled_ = true;
    const auto shadow      = render(true);
    Expect(
        ShadowDifference(shadow, render(false)) <= 4,
        "Morph position, normal, tangent, or shadow differed from the baked reference");
    scene.shadows_enabled_ = false;
    const auto noShadow = render(true);
    Expect(
        ShadowDifference(shadow, noShadow) > 16,
        "Morphed caster did not write visible shadow depth");

    // Shrinking the public binding must fail before any GPU reads a neighboring pose range.
    auto undersized = std::make_shared<Skin>(*skin);
    undersized->joints_.pop_back();
    undersized->inverse_bind_.pop_back();
    deformed->skin_ = undersized;
    bool rejected = false;
    try {
        static_cast<void>(render(true));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected, "Vertex shader could address an undersized joint palette");
    deformed->skin_ = skin;
    Expect(render(true).pixels_ == noShadow.pixels_, "Valid skin did not recover after rejection");
}

/**
 * @brief Compare a lit imported progressive pose against independently baked geometry.
 * @param renderer Device under test.
 */
void TestFbxBlendShapeRaster(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;

    const auto asset = ModelLoader{}.Load(
        std::filesystem::path{NXR_TEXTURE_FIXTURES} / "fbx-progressive-shape.fbx");
    const auto        imported = asset.scene_->Children().front();
    MeshPhongMaterial material;
    material.color_ = {0.7f, 0.35f, 0.15f, 1};
    for (const auto& primitive : imported->Children()) {
        dynamic_cast<Mesh&>(*primitive).material_ = material;
    }

    // Bake the FBX's 75% Bend and 25% Pinch with independent position and normal values.
    const Vec3          facing{0, 0, 1};
    std::vector<Vertex> vertices{
        {          {3, 4.0625f, 0}, {},                  facing},
        {          {5, 4.0625f, 0}, {},                  facing},
        {{5.25f, 5.375f, 0.09375f}, {}, {0.125f, 0.0625f, 0.5f}},
        {                {3, 5, 0}, {},                  facing},
    };
    auto baked = std::make_shared<Mesh>(
        std::make_shared<const Geometry>(
            std::move(vertices), std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3}),
        material);
    auto sun = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2.0f);
    sun->position_.Set(2, 1, 3);
    Scene scene;
    // Detach the authored model from the container to exclude the separate instance in the fixture.
    scene.Add(imported);
    scene.Add(baked);
    scene.Add(sun);
    scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 0.1f));
    PerspectiveCamera camera{42, 0.1f, 10};
    camera.position_.Set(4, 4.65f, 3.4f);
    camera.LookAt(4, 4.65f, 0);
    const SceneView view{scene, camera};
    baked->visible_     = false;
    const auto deformed = renderer.RenderToImage(view, {128, 96});
    baked->visible_     = true;
    imported->visible_  = false;
    Expect(
        ShadowDifference(deformed, renderer.RenderToImage(view, {128, 96})) <= 4,
        "FBX progressive positions or lighting differ from the independently baked pose");
}

#if defined(NXR_HAS_SKIA)
/**
 * @brief Verify explicit View updates are independent of the final blend and survive reordering.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestRetainedViews(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);
    constexpr PixelSize extent{32, 24};
    renderer.Resize(extent);

    Scene      scene;
    const auto mesh = std::make_shared<Mesh>(
        Geometry::Box(20, 20, 1),
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    scene.Add(mesh);
    const PerspectiveCamera camera;
    auto&                   sceneView = renderer.CreateView<SceneView>(scene, camera);
    Scene                   inset;
    inset.Add(std::make_shared<Mesh>(
        Geometry::Box(20, 20, 1),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    }));
    auto& panel = renderer.CreateView<ViewGroup>();
    panel.SetBounds({18, 12, 6, 6});
    auto& insetGroup = panel.Add(ViewGroup{});
    insetGroup.Add(SceneView{inset, camera});
    auto& hud = renderer.CreateView<SkiaView>();
    hud.SetBounds({4, 4, 8, 8});
    int paints = 0;
    renderer
        .CreateView<SkiaView>([&](SkCanvas& canvas) {
            ++paints;
            canvas.drawColor(SK_ColorYELLOW);
        })
        .SetBounds({22, 2, 4, 4});
    const auto compose = [&] { return renderer.ComposeToImage(extent); };
    ExpectPixel(compose(), 5, 5, {0, 0, 0, 0});
    Expect(paints == 0, "Compose invoked an unpainted SkiaView");

    renderer.UpdateViews();
    renderer.Draw(hud, [](SkCanvas& canvas) {
        Expect(canvas.recordingContext() != nullptr, "Explicit drawing received a CPU canvas");
        SkPaint paint;
        paint.setColor(SK_ColorRED);
        canvas.drawRect(SkRect::MakeXYWH(0, 0, 4, 8), paint);
        paint.setColor(SK_ColorGREEN);
        canvas.drawRect(SkRect::MakeXYWH(4, 0, 4, 8), paint);
    });
    const auto first = compose();
    ExpectPixel(first, 2, 5, {0, 0, 255, 255});
    ExpectPixel(first, 5, 5, {255, 0, 0, 255});
    ExpectPixel(first, 9, 5, {0, 255, 0, 255});
    ExpectPixel(first, 23, 3, {255, 255, 0, 255});
    ExpectPixel(first, 20, 14, {255, 0, 0, 255});
    // PNG exports use the View's own coordinates and straight alpha.
    const auto checkPng = [&](const View& view, PixelSize size, Pixel center) {
        const auto path = std::filesystem::temp_directory_path() /
                          ("nxr-view-" + std::to_string(std::random_device{}()) + ".png");
        try {
            renderer.SavePng(view, path);
            const auto texture = Texture::Load(path);
            Expect(
                texture->GetImage().size_ == size, "PNG extent disagrees with the retained View");
            ExpectPixel(texture->GetImage(), size.width_ / 2, size.height_ / 2, center);
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
            throw;
        }
        std::filesystem::remove(path);
    };
    hud.SetFilters({ViewFilter::Opacity(0.5f)});
    checkPng(hud, {8, 8}, {0, 255, 0, 128});
    hud.SetFilters({});
    checkPng(insetGroup, {6, 6}, {255, 0, 0, 255});
    checkPng(sceneView, extent, {0, 0, 255, 255});
    Expect(paints == 1, "Compose repainted the prepared SkiaView");
    Expect(compose().pixels_ == first.pixels_, "An unchanged View lost its retained image");

    mesh->material_ = MeshBasicMaterial{
        {0, 1, 1, 1}
    };
    hud.SetBounds({-2, 4, 8, 8});
    const auto moved = compose();
    ExpectPixel(moved, 0, 5, {255, 0, 0, 255});
    ExpectPixel(moved, 3, 5, {0, 255, 0, 255});
    ExpectPixel(moved, 9, 5, {0, 0, 255, 255});
    hud.visible_ = false;
    ExpectPixel(compose(), 3, 5, {0, 0, 255, 255});
    hud.visible_ = true;
    ExpectPixel(compose(), 3, 5, {0, 255, 0, 255});

    renderer.UpdateView(sceneView);
    ExpectPixel(compose(), 9, 5, {0, 255, 255, 255});
    ExpectPixel(compose(), 3, 5, {0, 255, 0, 255});
    renderer.Draw(hud, [](SkCanvas& canvas) { canvas.drawColor(SK_ColorMAGENTA); });
    const auto updated = compose();
    ExpectPixel(updated, 3, 5, {255, 0, 255, 255});
    ExpectPixel(updated, 9, 5, {0, 255, 255, 255});
    ExpectPixel(updated, 23, 3, {255, 255, 0, 255});
    Expect(renderer.Root().Remove(hud), "The owned tree did not remove a HUD View");
    ExpectPixel(compose(), 3, 5, {0, 255, 255, 255});

    // Rounding the fractional bounds makes the two-pixel backing span three screen pixels.
    // Its translucent edge must blend across the center pixel on every backend.
    auto& scaledHud = renderer.CreateView<SkiaView>();
    scaledHud.SetBounds({0.49f, 0, 2.49f, 1});
    renderer.Draw(scaledHud, [](SkCanvas& canvas) {
        SkPaint paint;
        paint.setColor(SK_ColorRED);
        canvas.drawRect(SkRect::MakeWH(1, 1), paint);
    });
    const auto scaled = compose();
    ExpectPixel(scaled, 0, 0, {255, 0, 0, 255});
    ExpectPixel(scaled, 1, 0, {128, 127, 127, 255});
    ExpectPixel(scaled, 2, 0, {0, 255, 255, 255});
    renderer.Root().Clear();
    ExpectPixel(compose(), 20, 14, {0, 0, 0, 0});
    Expect(paints == 1, "Updating one View redrew an unrelated SkiaView");
    renderer.SetTransparentBackground(false);
    std::cout
        << "Independent View updates, GPU SkCanvas, retained pixels and resampling passed\n";
}

/**
 * @brief Blend GPU Skia layers with 3D and verify clip origin, scale, filters and recovery.
 * @param renderer Renderer instance used by the test or capture.
 * @return Image of the clipped and filtered GPU layers for backend comparison.
 */
XOS::Nerion::Image TestSkiaViews(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 0});
    Scene scene;
    scene.Add(std::make_shared<Mesh>(
        Geometry::Box(20, 20, 1),
        MeshBasicMaterial{
            {0, 0, 1, 1}
    }));
    const PerspectiveCamera camera;
    ViewGroup               root;
    root.Add(SceneView{scene, camera});
    auto& group = root.Add(ViewGroup{});
    group.SetBounds({4, 4, 20, 16});
    group.SetFilters({ViewFilter::Opacity(0.5f)});
    auto& hud = group.Add(SkiaView{[](SkCanvas& canvas) {
        Expect(canvas.recordingContext() != nullptr, "SkiaView received a CPU canvas");
        SkPaint paint;
        paint.setColor(SK_ColorRED);
        canvas.drawRect(SkRect::MakeXYWH(4, 0, 3, 4), paint);
    }});
    hud.SetBounds({-3, 2, 12, 12});
    auto& path = root.Add(SkiaView{[](SkCanvas& canvas) {
        SkPaint paint;
        paint.setColor(SK_ColorGREEN);
        SkPathBuilder triangle;
        triangle.moveTo(0, 0).lineTo(9, 0).lineTo(0, 12).close();
        canvas.drawPath(triangle.detach(), paint);
    }});
    path.SetBounds({21, 6, 9, 12});
    const auto read  = [&] { return renderer.RenderToImage(root, {64, 48}, 2); };
    const auto first = read();
    ExpectPixel(first, 11, 14, {128, 0, 127, 255});
    ExpectPixel(first, 8, 14, {0, 0, 255, 255});
    ExpectPixel(first, 44, 16, {0, 255, 0, 255});
    ExpectPixel(first, 58, 32, {0, 0, 255, 255});

    Scene      foreground;
    const auto cube = std::make_shared<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    cube->position_.z_ = -0.5f;
    foreground.Add(cube);
    ViewGroup layers;
    layers.Add(SceneView{scene, camera});
    layers.Add(SkiaView{[](SkCanvas& canvas) { canvas.drawColor(SK_ColorGREEN); }})
        .SetBounds({10, 8, 20, 12});
    auto& preview = layers.Add(SceneView{foreground, camera});
    preview.SetBounds({14, 10, 14, 8});
    preview.SetFilters({ViewFilter::Opacity(0.5f)});
    // A filtered 3D layer blends over Skia while its empty pixels preserve the lower layers.
    const auto ordered = renderer.RenderToImage(layers, {64, 48}, 2);
    ExpectPixel(ordered, 42, 28, {128, 127, 0, 255});
    ExpectPixel(ordered, 30, 22, {0, 255, 0, 255});
    ExpectPixel(ordered, 7, 9, {0, 0, 255, 255});

    const SkiaView failing{[](SkCanvas& canvas) {
        canvas.drawColor(SK_ColorYELLOW);
        throw std::runtime_error("Skia painter failure");
    }};
    bool           threw = false;
    try {
        static_cast<void>(renderer.RenderToImage(failing, {17, 15}));
    } catch (const std::runtime_error& error) {
        threw = std::string_view{error.what()} == "Skia painter failure";
    }
    Expect(threw, "Skia painter failure was not propagated");
    Expect(read().pixels_ == first.pixels_, "Skia painter leaked GPU state into the next frame");
    const SkiaView reentrant{[&](SkCanvas& canvas) {
        bool rejected = false;
        try {
            static_cast<void>(read());
        } catch (const std::logic_error&) {
            rejected = true;
        }
        Expect(rejected, "Skia painter was allowed to replace the submitted frame plan");
        canvas.drawColor(SK_ColorGREEN);
    }};
    ExpectPixel(renderer.RenderToImage(reentrant, {16, 16}), 8, 8, {0, 255, 0, 255});

    // Output conversion must preserve alpha when Skia composites into a linear HDR root.
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const SkiaView hdr{[](SkCanvas& canvas) { canvas.drawColor(0x8080ff00); }};
    const auto     pixel = ReadPixel(renderer.RenderToImage(hdr, {16, 16}), 8, 8);
    Expect(pixel[1] > 100 && std::abs(pixel[3] - 128) <= 1, "Skia HDR output lost color or alpha");
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    std::cout << "GPU Skia View Tree, clipping, filtering, and painter recovery passed\n";
    return first;
}
#endif

/**
 * @brief Keep subtexel shadow comparisons aligned on the uniformly lit face of a caster.
 * @param renderer Device used to render the normal-quality mixed-light fixture.
 */
void TestShadowFilterAlignment(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    /*
     * The mixed room from material-light-reference.py preserves the camera, receiver
     * angles and shadow-texel boundaries that produced isolated dark pixels.
     */
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-shadow-filter-room.glb";
    Scene      scene;
    const auto camera = test::LoadMaterialLightRoom(scene, path, true);
    scene.SetRenderQuality(RenderQuality::NORMAL);
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const auto image = renderer.RenderToImage(SceneView{scene, *camera}, {640, 400});
    renderer.SetOutputTransform({});

    /*
     * The crop stays within the lit top face. Allow shading variation across the
     * face while detecting isolated samples drawn from the wrong shadow quad.
     */
    for (int y = 198; y < 204; ++y) {
        for (int x = 124; x < 178; ++x) {
            Expect(ReadPixel(image, x, y)[0] >= 60,
                   "Shadow filtering darkened an isolated pixel on the lit caster");
        }
    }
}

/**
 * @brief Exercise the full forward fragment with a live depth atlas and refraction backdrop.
 * @param renderer Device that must keep ordinary and layered materials in separate pipelines.
 */
void TestLayeredGlassShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadow_map_size_ = 128;
    scene.shadows_enabled_ = true;
    scene.background_      = Color{0.18f, 0.21f, 0.28f, 1};
    const auto light       = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3);
    light->position_.Set(1, 2, 3);
    light->cast_shadow_ = true;
    const auto blocker =
        scene.CreateChild<Mesh>(Geometry::Box(0.25f, 0.25f, 0.25f), MeshStandardMaterial{});
    blocker->position_.Set(0.35f, 0.4f, 1);
    blocker->cast_shadow_ = true;
    const auto pane =
        scene.CreateChild<Mesh>(Geometry::Sphere(0.8f, 24, 16), MeshStandardMaterial{});
    pane->receive_shadow_ = true;
    PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    const SceneView      view{scene, camera};
    MeshStandardMaterial glass;
    glass.transmission_          = 0.8f;
    glass.thickness_             = 1.6f;
    glass.roughness_             = 0.2f;
    MeshStandardMaterial layered = glass;
    layered.anisotropy_          = 0.5f;
    layered.dispersion_          = 0.25f;
    layered.iridescence_         = 0.6f;
    layered.clearcoat_           = 0.5f;
    layered.sheen_color_         = {0.2f, 0.4f, 0.9f, 1};
    layered.sheen_roughness_     = 0.4f;
    for (bool high : {false, true}) {
        /*
         * Keep the same geometry and light across PSO changes. A blank image
         * or a stale standard-material pipeline cannot satisfy both captures.
         */
        scene.SetHighQualityRendering(high);
        pane->SetMaterial(glass);
        const auto simple = renderer.RenderToImage(view, {96, 96});
        pane->SetMaterial(layered);
        const auto coated = renderer.RenderToImage(view, {96, 96});
        Expect(
            ImageByteDifference(simple, coated) > 256,
            "Layered transmissive PBR did not change the shadowed receiver");
    }
}

/**
 * @brief Verify isolated lighting, depth, coverage and filter controls for every punctual light.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestShadowMaps(XOS::Nerion::Isolated& renderer) {
    TestLayeredGlassShadows(renderer);
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadow_map_size_ = 256;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(7, 0.12f, 6), MeshStandardMaterial{});
    floor->position_.y_    = -0.06f;
    floor->receive_shadow_ = true;
    scene.Add(floor);
    MeshStandardMaterial material;
    material.color_      = {0.15f, 0.18f, 0.25f, 1};
    const auto caster    = std::make_shared<Mesh>(Geometry::Box(0.82f, 0.8f, 0.82f), material);
    caster->position_.y_ = 1.35f;
    caster->cast_shadow_ = true;
    scene.Add(caster);
    scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 0.2f));
    PerspectiveCamera camera;
    camera.position_.Set(0, 6, 0);
    const SceneView     view{scene, camera};
    constexpr PixelSize size{176, 144};
    const auto          directional = std::make_shared<DirectionalLight>();
    const auto          spot        = std::make_shared<SpotLight>(Color{1, 1, 1, 1}, 55, 18);
    const auto          point       = std::make_shared<PointLight>(Color{1, 1, 1, 1}, 55, 18);
    spot->angle_                    = 0.78f;
    spot->penumbra_                 = 0.2f;
    constexpr Color clear{0.03f, 0.04f, 0.07f, 1};
    renderer.SetClearColor(clear);
    const auto checkLight = [&](const std::shared_ptr<Object3D>& light, LightShadow& settings) {
        light->position_.Set(-3, 6, 0);
        light->cast_shadow_ = true;
        settings.far_plane_ = 20;
        settings.bias_      = -0.0003f;
        settings.radius_    = 0;
        scene.Add(light);
        scene.shadows_enabled_ = false;
        const auto off         = renderer.RenderToImage(view, size);
        scene.shadows_enabled_ = true;
        const auto hard        = renderer.RenderToImage(view, size);
        Expect(ShadowDifference(off, hard) > 40, "Punctual light failed to shadow the receiver");

        // The camera color mask does not remove the caster from the light's depth pass.
        caster->material_.color_write_ = false;
        const auto maskedHard = renderer.RenderToImage(view, size);
        scene.shadows_enabled_ = false;
        const auto maskedOff = renderer.RenderToImage(view, size);
        Expect(ShadowDifference(maskedOff, maskedHard) > 40,
               "Masking camera color removed the caster's shadow");
        caster->material_.color_write_ = true;
        scene.shadows_enabled_ = true;

        settings.radius_ = 5;
        const auto soft  = renderer.RenderToImage(view, size);
        Expect(ShadowDifference(hard, soft) > 8, "Shadow radius failed to soften the projection");
        light->cast_shadow_ = false;
        Expect(
            renderer.RenderToImage(view, size).pixels_ == off.pixels_,
            "Disabling light shadows changed direct lighting");
        light->cast_shadow_    = true;
        floor->receive_shadow_ = false;
        Expect(
            renderer.RenderToImage(view, size).pixels_ == off.pixels_,
            "Shadow affected a disabled receiver");
        floor->receive_shadow_ = true;
        caster->cast_shadow_   = false;
        Expect(
            renderer.RenderToImage(view, size).pixels_ == off.pixels_,
            "Disabled caster still occluded the light");
        caster->cast_shadow_ = true;
        scene.Remove(*light);
    };
    checkLight(directional, directional->shadow_);
    checkLight(spot, spot->shadow_);
    checkLight(point, point->shadow_);

    // The coated GLES variant uses a single raw shadow sampler at the minimum sampler budget.
    // Execute the same depth, coverage and soft-shadow checks through that material pipeline.
    auto* receiver                 = floor->material_.Standard();
    receiver->clearcoat_           = 0.8f;
    receiver->clearcoat_roughness_ = 0.4f;
    checkLight(directional, directional->shadow_);
    receiver->clearcoat_ = 0;

    // At equal filter limits a floating blocker produces more partial-coverage pixels.
    scene.Add(directional);
    directional->shadow_.normal_bias_ = 0.004f;
    const auto measurePenumbra        = [&](float height) {
        caster->position_.y_              = height;
        scene.shadows_enabled_            = false;
        const auto unshadowed             = renderer.RenderToImage(view, size);
        scene.shadows_enabled_            = true;
        directional->shadow_.radius_      = 0;
        const auto hard                   = renderer.RenderToImage(view, size);
        directional->shadow_.radius_      = 10;
        directional->shadow_source_angle_ = 0.13f;
        const auto  soft                  = renderer.RenderToImage(view, size);
        std::size_t penumbra              = 0;
        for (std::size_t i = 0; i < soft.pixels_.size(); i += 4) {
            const auto level = int(soft.pixels_[i]);
            if (int(hard.pixels_[i]) + 5 < level && level + 5 < int(unshadowed.pixels_[i])) {
                ++penumbra;
            }
        }
        return penumbra;
    };
    const auto contact   = measurePenumbra(0.40f);
    const auto separated = measurePenumbra(2.0f);
    Expect(separated > contact + 8, "Directional penumbra did not grow with blocker distance");

    // A fully masked caster may still have geometry in the shadow pass, but writes no depth.
    XOS::Nerion::Image cutout{
        {1, 1},
        {255, 255, 255, 0}
    };
    caster->material_.map_                    = std::make_shared<Texture>(std::move(cutout));
    caster->material_.Standard()->alpha_test_ = 0.5f;
    scene.shadows_enabled_                    = false;
    const auto maskedOff                      = renderer.RenderToImage(view, size);
    scene.shadows_enabled_                    = true;
    Expect(
        renderer.RenderToImage(view, size).pixels_ == maskedOff.pixels_,
        "Alpha-masked caster wrote shadow depth");

    // The caster now has both partial coverage and displacement. First draw with baked UV0
    // so the next capture can compare both fragment coverage and shadow depth against it.
    const auto coverage          = std::make_shared<Texture>(Image{
                 {2, 1},
                 {255, 255, 255, 0, 255, 255, 255, 255}
    });
    const auto height            = std::make_shared<Texture>(Image{
                   {2, 1},
                   {0, 0, 0, 255, 255, 255, 255, 255}
    });
    auto&      surface           = *caster->material_.Standard();
    caster->material_.map_       = coverage;
    caster->position_.y_         = 1.35f;
    surface.displacement_map_    = height;
    surface.displacement_scale_  = 0.34f;
    directional->shadow_.radius_ = 0;
    const auto baked             = renderer.RenderToImage(view, size);

    const auto                         vertices = caster->GetGeometry()->Vertices();
    std::vector<Geometry::SecondaryUv> secondary;
    secondary.reserve(vertices.size());
    for (const auto& vertex : vertices) {
        // Store the inverse of each map's transform in a different channel. This reproduces
        // baked UV0 only when the renderer uses that binding's own channel and matrix.
        const auto uv = vertex.uv_;
        secondary.push_back({
            Vec2{},
            Vec2{uv.y_, 1 - uv.x_},
            Vec2{1 - uv.x_, uv.y_}
        });
    }
    const auto mappedGeometry = std::make_shared<Geometry>(
        std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::move(secondary));
    const auto mapped      = std::make_shared<Mesh>(mappedGeometry, caster->material_);
    mapped->position_      = caster->position_;
    mapped->cast_shadow_   = true;
    mapped->material_.map_ = Texture::WithCoordinates(
        coverage,
        {
            .channel_ = 2, .offset_ = {1, 0},
                 .rotation_ = std::numbers::pi_v<float> / 2
    });
    auto& displacement = mapped->material_.Standard()->displacement_map_;
    displacement       = Texture::WithCoordinates(
        height,
        {
                  .channel_ = 3, .offset_ = { 1, 0},
                       .scale_ = {-1, 1}
    });
    scene.Remove(*caster);
    scene.Add(mapped);

    const auto mappedImage = renderer.RenderToImage(view, size);
    Expect(
        ShadowDifference(baked, mappedImage) <= 4,
        "Independent cutout and displacement UVs disagreed with the baked image");
    /*
     * Re-express the base color mask as a separate green-channel map with the same UV.
     * Camera coverage and the displaced caster's shadow should retain the same silhouette.
     */
    const auto baseMask = mapped->material_.map_;
    const auto green = std::make_shared<Texture>(
        Image{{2, 1}, {255, 0, 255, 255, 0, 255, 0, 0}});
    auto& alpha = mapped->material_.Standard()->alpha_map_;
    alpha = Texture::WithCoordinates(green, baseMask->Coordinates());
    mapped->material_.map_.reset();
    Expect(ShadowDifference(mappedImage, renderer.RenderToImage(view, size)) <= 4,
           "Independent green alpha changed the displaced camera or shadow silhouette");
    mapped->material_.map_ = baseMask;
    alpha.reset();
    scene.shadows_enabled_ = false;
    Expect(
        ShadowDifference(mappedImage, renderer.RenderToImage(view, size)) > 30,
        "The alternate UV caster did not shadow its receiver");
    scene.shadows_enabled_ = true;
    displacement.reset();
    Expect(
        ShadowDifference(mappedImage, renderer.RenderToImage(view, size)) > 30,
        "The alternate UV displacement did not affect the caster");

    // Replace the illuminated mesh with an unlit cutout that uses the same mapped UV. A basic
    // material must still project the visible fragments when the receiving floor is illuminated.
    MeshBasicMaterial mask;
    mask.color_             = caster->material_.color_;
    mask.map_               = mapped->material_.map_;
    mask.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    auto unlit              = std::make_shared<Mesh>(mappedGeometry, std::move(mask));
    unlit->position_        = mapped->position_;
    unlit->cast_shadow_     = true;
    scene.Remove(*mapped);
    scene.Add(unlit);
    const auto basicShadow = renderer.RenderToImage(view, size);
    scene.shadows_enabled_ = false;
    Expect(
        ShadowDifference(basicShadow, renderer.RenderToImage(view, size)) > 30,
        "The unlit cutout did not project a shadow");

    // Uniform alpha zero must suppress all depth, both with a bound texture and without one.
    unlit->material_.color_.a_ = 0;
    const auto emptyMask       = renderer.RenderToImage(view, size);
    scene.shadows_enabled_     = true;
    Expect(
        renderer.RenderToImage(view, size).pixels_ == emptyMask.pixels_,
        "A fully discarded unlit texture cast a shadow");
    unlit->material_.map_.reset();
    Expect(
        renderer.RenderToImage(view, size).pixels_ == emptyMask.pixels_,
        "A fully discarded uniform unlit material cast a shadow");
    TestShadowFilterAlignment(renderer);
}

/**
 * @brief Compare interpolated vertex-alpha cutouts to the equivalent clipped shadow geometry.
 * @param renderer Device used for color and depth coverage verification.
 */
void TestVertexColorShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadow_map_size_ = 256;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(7, 0.12f, 6), MeshStandardMaterial{});
    floor->position_.y_    = -0.06f;
    floor->receive_shadow_ = true;
    scene.Add(floor);
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 1.8f);
    sun->position_.Set(-2, 5, 1);
    sun->cast_shadow_    = true;
    sun->shadow_.radius_ = 0;
    sun->shadow_extent_  = 4;
    scene.Add(sun);
    PerspectiveCamera camera;
    camera.position_.Set(0, 6, 0);
    const SceneView view{scene, camera};
    renderer.SetClearColor({0, 0, 0, 1});

    // A linear left-to-right alpha crosses 0.5 at X = 0. The right half of the same
    // rectangle is the independent geometry reference for both its color and its shadow.
    const auto plane = [](float left, std::vector<Color> colors) {
        return std::make_shared<Geometry>(
            std::vector<Vertex>{
                {  {left, 0, 0.47f}, {0, 1}, {0, 1, 0}},
                { {0.65f, 0, 0.47f}, {1, 1}, {0, 1, 0}},
                { {left, 0, -0.47f}, {0, 0}, {0, 1, 0}},
                {{0.65f, 0, -0.47f}, {1, 0}, {0, 1, 0}},
        },
            std::vector<std::uint32_t>{2, 0, 3, 3, 0, 1},
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors));
    };
    const auto masked = plane(
        -0.65f,
        {
            {1, 1, 1, 0},
            {1, 1, 1, 1},
            {1, 1, 1, 0},
            {1, 1, 1, 1}
    });
    const auto        cropped = plane(0.0f, {});
    MeshBasicMaterial basic;
    basic.color_             = {0.15f, 0.25f, 0.4f, 1};
    basic.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    MeshStandardMaterial standard;
    standard.color_        = basic.color_;
    standard.double_sided_ = true;
    standard.map_          = std::make_shared<Texture>(Image{
                 {1, 1},
                 {255, 255, 255, 128}
    });
    standard.alpha_test_   = 64.0f / 255.0f;
    constexpr PixelSize kSize{176, 144};
    for (const auto& material : std::array<MeshMaterial, 2>{basic, standard}) {
        const auto gradient    = std::make_shared<Mesh>(masked, material);
        const auto reference   = std::make_shared<Mesh>(cropped, material);
        gradient->position_.y_ = reference->position_.y_ = 1.2f;
        gradient->cast_shadow_ = reference->cast_shadow_ = true;
        scene.shadows_enabled_                           = true;
        scene.Add(gradient);
        const auto actual = renderer.RenderToImage(view, kSize);
        scene.Remove(*gradient);
        scene.Add(reference);
        const auto expected = renderer.RenderToImage(view, kSize);
        Expect(
            ShadowDifference(actual, expected) <= 6,
            "Interpolated vertex alpha disagreed with geometric clipping in color or shadow");
        scene.shadows_enabled_ = false;
        Expect(
            ShadowDifference(expected, renderer.RenderToImage(view, kSize)) > 30,
            "The cropped reference did not project a visible shadow");
        scene.Remove(*reference);
    }

    // A striped PBR alpha map in the packed atlas should cut identical color and depth shapes.
    standard.diffuse_roughness_ = 0.35f;
    standard.diffuse_roughness_map_ = std::make_shared<const Texture>(
        Image{1, 1, {192, 255, 255, 255}});
    const auto clipped = scene.CreateChild<Mesh>(cropped, standard);
    clipped->position_.y_ = 1.2f;
    clipped->cast_shadow_ = true;
    scene.shadows_enabled_ = true;
    const auto expected = renderer.RenderToImage(view, kSize);
    scene.Remove(*clipped);

    standard.alpha_map_ = std::make_shared<const Texture>(
        Image{2, 1, {255, 0, 255, 255, 255, 255, 255, 255}},
        TextureColorSpace::LINEAR,
        TextureSampling{.magnification_ = TextureSampling::Filter::NEAREST});
    const auto textured = scene.CreateChild<Mesh>(plane(-0.65f, {}), standard);
    textured->position_.y_ = 1.2f;
    textured->cast_shadow_ = true;
    Expect(
        ShadowDifference(renderer.RenderToImage(view, kSize), expected) <= 6,
        "The packed PBR alpha map disagreed with geometric clipping in color or shadow");
}

/**
 * @brief Verify that views with different atlas sizes keep their own shadows and refraction.
 * @param renderer Renderer instance used by the test or capture.
 * @param ssaa Pattern configured on both views while exercising the shared atlas.
 */
void TestShadowViewReuse(XOS::Nerion::Isolated& renderer, const XOS::Nerion::SsaaOptions& ssaa = {.samples_ = 1}) {
    using namespace XOS::Nerion;
    Scene      left;
    Scene      right;
    const auto configure = [](Scene& scene, unsigned mapSize, float lightX, bool glass) {
        scene.shadows_enabled_ = true;
        scene.shadow_map_size_ = mapSize;
        scene.background_      = Color{0.34f, 0.26f, 0.17f, 1};
        MeshStandardMaterial surface;
        surface.roughness_     = 0.46f;
        surface.transmission_  = glass ? 0.55f : 0.0f;
        const auto floor       = std::make_shared<Mesh>(Geometry::Box(6, 0.12f, 5), surface);
        floor->position_.y_    = -0.06f;
        floor->receive_shadow_ = true;
        scene.Add(floor);
        const auto caster    = std::make_shared<Mesh>(Geometry::Box(0.95f, 0.8f, 0.9f));
        caster->position_.y_ = 1.2f;
        caster->cast_shadow_ = true;
        scene.Add(caster);
        const auto light       = std::make_shared<DirectionalLight>(Color{1, 0.87f, 0.72f, 1}, 3);
        light->cast_shadow_    = true;
        light->shadow_extent_  = 3;
        light->shadow_.bias_   = -0.0003f;
        light->shadow_.radius_ = 3;
        light->position_.Set(lightX, 6, 0);
        scene.Add(light);
    };
    // The smaller atlas must sample the correct texels even when it shares a larger allocation.
    configure(left, 128, -3, false);
    configure(right, 256, 3, true);
    left.SetSsaa(ssaa);
    right.SetSsaa(ssaa);
    PerspectiveCamera camera;
    camera.position_.Set(0, 6, 0);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    constexpr PixelSize size{96, 80};
    const auto          leftOnly  = renderer.RenderToImage(SceneView{left, camera}, size);
    const auto          rightOnly = renderer.RenderToImage(SceneView{right, camera}, size);
    right.shadows_enabled_        = false;
    Expect(
        ShadowDifference(rightOnly, renderer.RenderToImage(SceneView{right, camera}, size)) > 16,
        "Transmissive receiver failed to receive a shadow");
    right.shadows_enabled_ = true;
    ViewGroup group;
    group.Add(SceneView{left, camera}).SetBounds({0, 0, 96, 80});
    group.Add(SceneView{right, camera}).SetBounds({96, 0, 96, 80});
    const PixelSize combinedSize{2 * size.width_, size.height_};
    const auto      combined = renderer.RenderToImage(group, combinedSize);
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < size.width_; ++x) {
            ExpectPixel(combined, x, y, ReadPixel(leftOnly, x, y));
            ExpectPixel(combined, x + size.width_, y, ReadPixel(rightOnly, x, y));
        }
    }
    Expect(
        renderer.ComposeToImage(group, combinedSize).pixels_ == combined.pixels_,
        "Retained Views lost their shadowed color");
    renderer.SetOutputTransform({});
}

/**
 * @brief Verify dielectric reflection, channel selection, texture transfer and metallic
 * independence.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestSpecularReflectance(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene             scene;
    PerspectiveCamera camera;
    const SceneView   view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 1});
    MeshStandardMaterial black;
    black.color_     = {0, 0, 0, 1};
    black.roughness_ = 0.55f;
    const auto mesh  = std::make_shared<Mesh>(Geometry::Box(1, 1, 0.05f), black);
    scene.Add(mesh);
    const auto lamp = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 12);
    lamp->position_.Set(0, 0, 1);
    scene.Add(lamp);
    const auto render   = [&] { return renderer.RenderToImage(view, {48, 48}); };
    auto&      material = *mesh->material_.Standard();
    Expect(
        ReadPixel(render(), 24, 24)[0] > 70, "Default dielectric produced no measurable highlight");
    material.specular_intensity_ = 0;
    ExpectPixel(render(), 24, 24, {0, 0, 0, 255});

    material.specular_intensity_     = 0.7f;
    material.specular_intensity_map_ = std::make_shared<Texture>(
        Image{
            {1, 1},
            {255, 7, 45, 128}
    },
        TextureColorSpace::LINEAR);
    material.specular_color_map_ = std::make_shared<Texture>(
        Image{
            {1, 1},
            {64, 128, 231, 1}
    },
        TextureColorSpace::SRGB);
    const auto mapped = ReadPixel(render(), 24, 24);
    Expect(
        mapped[2] > 20 && mapped[2] > mapped[1] && mapped[1] > mapped[0],
        "Colored dielectric reflection did not follow the texture's RGB");
    const auto srgbToLinear = [](float value) { return std::pow((value + 0.055f) / 1.055f, 2.4f); };
    material.specular_intensity_map_.reset();
    material.specular_color_map_.reset();
    material.specular_intensity_ *= 128.0f / 255.0f;
    material.specular_color_ = {
        srgbToLinear(64.0f / 255.0f),
        srgbToLinear(128.0f / 255.0f),
        srgbToLinear(231.0f / 255.0f),
        1};
    ExpectPixel(render(), 24, 24, mapped, 1);

    // Legacy IOR and an F0 saturated before weighting both produce a constant Fresnel term.
    material.specular_intensity_ = 0.25f;
    lamp->intensity_             = 1;
    material.specular_color_     = {40, 40, 40, 1};
    const auto saturated         = ReadPixel(render(), 24, 24);
    Expect(saturated[0] > 30, "Specular color was clamped after the intensity multiplier");
    material.ior_            = 0;
    material.specular_color_ = {1, 1, 1, 1};
    ExpectPixel(render(), 24, 24, saturated, 1);
    material.ior_ = 1.5f;

    /*
     * The r187 physical shader subtracts single and multiple scattering
     * per channel. A red dielectric lobe leaves less diffuse red under
     * white ambient light. Compare the linear RGBA8 target before sRGB.
     */
    material.specular_intensity_ = 1;
    material.specular_color_     = {1, 0, 0, 1};
    lamp->intensity_             = 0;
    const auto ambient           = std::make_shared<AmbientLight>();
    scene.Add(ambient);
    mesh->material_.color_ = {0.5f, 0.5f, 0.5f, 1};
    ExpectPixel(render(), 24, 24, {39, 41, 41, 255}, 1);
    scene.Remove(*ambient);

    const std::array<float, 3> radiance{0.6f, 0.6f, 0.6f};
    scene.environment_       = Environment::FromEquirectangular({1, 1}, radiance);
    mesh->material_.color_   = {0, 0, 0, 1};
    material.specular_color_ = {2, 2, 2, 1};
    Expect(
        ReadPixel(render(), 24, 24)[0] >= 5,
        "Specular strength did not reach environment lighting");
    material.specular_intensity_ = 0;
    ExpectPixel(render(), 24, 24, {0, 0, 0, 255});

    material.metalness_    = 1;
    mesh->material_.color_ = {0.3f, 0.2f, 0.1f, 1};
    const auto metal       = render();
    Expect(ReadPixel(metal, 24, 24)[0] > 25, "Metallic environment lobe disappeared");
    material.specular_intensity_ = 1;
    material.specular_color_     = {0.2f, 1, 0.4f, 1};
    Expect(metal.pixels_ == render().pixels_, "Dielectric controls changed a metallic lobe");
}

/**
 * @brief Verify glass absorption, preserved opaque depth and separate View backdrops.
 * @param renderer Renderer instance used by the test or capture.
 * @param samples Scene geometry samples used by the transmission passes.
 * @param ssaa Supersampling controls for jittered transmission.
 */
void TestTransmission(
    XOS::Nerion::Isolated&          renderer,
    unsigned                samples = 1,
    const XOS::Nerion::SsaaOptions& ssaa    = {.samples_ = 1}) {
    XOS::Nerion::Scene             scene;
    scene.SetMsaaSamples(samples);
    scene.SetSsaa(ssaa);
    XOS::Nerion::PerspectiveCamera camera;
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0.8f, 0.8f, 0.8f, 1});
    XOS::Nerion::MeshStandardMaterial glass;
    glass.roughness_    = 0;
    glass.transmission_ = 1;
    auto mesh           = std::make_shared<XOS::Nerion::Mesh>(XOS::Nerion::Geometry::Box(), glass);
    scene.Add(mesh);
    const XOS::Nerion::SceneView view{scene, camera};
    const auto           thin = ReadPixel(renderer.RenderToImage(view, {48, 48}), 24, 24);
    Expect(
        thin[0] >= 190 && thin[2] == thin[0] && thin[3] == 255,
        "Thin glass lost the opaque backdrop");

    auto* material                = mesh->material_.Standard();
    material->specular_intensity_ = 0;
    ExpectPixel(renderer.RenderToImage(view, {48, 48}), 24, 24, {204, 204, 204, 255});
    material->specular_intensity_   = 1;
    material->thickness_            = 1;
    material->attenuation_distance_ = 1;
    material->attenuation_color_    = {0.25f, 0.5f, 1, 1};
    const auto thick                = ReadPixel(renderer.RenderToImage(view, {48, 48}), 24, 24);
    Expect(
        thick[0] < thin[0] / 3 && thick[1] < thin[1] * 3 / 5 && thick[2] == thin[2],
        "Volume absorption does not follow the configured color and thickness");

    // A clearcoat lobe must coexist with backdrop sampling and colored volume absorption.
    const std::array<float, 3> radiance{1.5f, 0.2f, 0.2f};
    scene.environment_             = XOS::Nerion::Environment::FromEquirectangular({1, 1}, radiance);
    const auto beforeCoat          = ReadPixel(renderer.RenderToImage(view, {48, 48}), 24, 24);
    material->clearcoat_           = 1;
    material->clearcoat_roughness_ = 0.2f;
    const auto withCoat            = ReadPixel(renderer.RenderToImage(view, {48, 48}), 24, 24);
    Expect(
        withCoat[0] > beforeCoat[0] + 5 && withCoat[2] > withCoat[0] + 60 &&
            withCoat[3] == beforeCoat[3],
        "Clearcoat displaced the backdrop or changed volume coverage");
    // With transmission and all coat bindings live, anisotropy must leave refraction intact.
    material->anisotropy_ = 1;
    material->anisotropy_map_ = std::make_shared<XOS::Nerion::Texture>(XOS::Nerion::Image{1, 1, {255, 128, 255, 255}});
    ExpectPixel(renderer.RenderToImage(view, {48, 48}), 24, 24, withCoat);
    material->iridescence_ = 0.8f;
    material->iridescence_map_ = std::make_shared<XOS::Nerion::Texture>(XOS::Nerion::Image{1, 1, {255, 0, 0, 255}});
    material->iridescence_thickness_map_ = std::make_shared<XOS::Nerion::Texture>(XOS::Nerion::Image{1, 1, {0, 180, 0, 255}});
    const auto withFilm = ReadPixel(renderer.RenderToImage(view, {48, 48}), 24, 24);
    Expect(withFilm[2] > withFilm[0] + 60 && withFilm[3] == withCoat[3],
           "Packed thin-film maps displaced the transmitted backdrop");

    /*
     * A coverage image shares the optional material data table with film and anisotropy.
     * Its green channel must preserve the volume at one and reveal the backdrop at zero.
     */
    material->alpha_test_ = 0.5f;
    material->alpha_map_  = std::make_shared<XOS::Nerion::Texture>(XOS::Nerion::Image{
        1, 1, {0, 255, 0, 0}
    });
    ExpectPixel(renderer.RenderToImage(view, {48, 48}), 24, 24, withFilm);
    material->alpha_map_ = std::make_shared<XOS::Nerion::Texture>(XOS::Nerion::Image{
        1, 1, {255, 0, 255, 255}
    });
    ExpectPixel(renderer.RenderToImage(view, {48, 48}), 24, 24, {204, 204, 204, 255});
    material->alpha_map_.reset();
    material->alpha_test_ = 0;

    auto foreground = std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(),
        XOS::Nerion::MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    foreground->position_.z_ = 1.5f;
    scene.Add(foreground);
    // The foreground tests preserved depth. The untouched corner tests that opaque color
    // survives both the backdrop and final resolve on the same View.
    const auto occluded = renderer.RenderToImage(view, {48, 48});
    ExpectPixel(occluded, 24, 24, {255, 0, 0, 255});
    ExpectPixel(occluded, 1, 1, {204, 204, 204, 255});

    // Both Views have the same physical extent, so they can reuse capture storage. Their
    // glass must sample the current View, including when the backdrop contains HDR radiance.
    XOS::Nerion::Scene left;
    XOS::Nerion::Scene right;
    left.SetMsaaSamples(samples);
    right.SetMsaaSamples(samples);
    left.SetSsaa(ssaa);
    right.SetSsaa(ssaa);
    left.background_  = XOS::Nerion::Color{1.5f, 0.5f, 0.25f, 1};
    right.background_ = XOS::Nerion::Color{0.5f, 1.5f, 0.75f, 1};
    XOS::Nerion::MeshStandardMaterial tinted;
    tinted.transmission_         = 1;
    tinted.ior_                  = 1;
    tinted.thickness_            = 1;
    tinted.attenuation_distance_ = 1;
    tinted.attenuation_color_    = {0.5f, 0.5f, 0.5f, 1};
    const auto geometry          = XOS::Nerion::Geometry::Box();
    left.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, tinted));
    right.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, tinted));
    XOS::Nerion::ViewGroup group;
    group.Add(XOS::Nerion::SceneView{left, camera}).SetBounds({0, 0, 49, 41});
    group.Add(XOS::Nerion::SceneView{right, camera}).SetBounds({49, 0, 49, 41});
    renderer.SetOutputTransform({.linear_hdr_ = true});
    const auto combined = renderer.RenderToImage(group, {98, 41});
    ExpectPixel(combined, 24, 20, {191, 64, 32, 255}, 2);
    ExpectPixel(combined, 73, 20, {64, 191, 96, 255}, 2);
    Expect(
        renderer.ComposeToImage(group, {98, 41}).pixels_ == combined.pixels_,
        "Retained glass Views did not reproduce their completed color");
    renderer.SetOutputTransform({});
}

/**
 * @brief Place opaque and translucent triangles at fractional positions for AA comparisons.
 * @param scene Scene receiving the triangle pair.
 * @param size Pixel extent spanned by the orthographic camera.
 */
void AddCoverageTriangles(XOS::Nerion::Scene& scene, XOS::Nerion::PixelSize size) {
    using namespace XOS::Nerion;
    const auto vertex = [&](float x, float y, float z) -> Vertex {
        return {
            {2 * x / size.width_ - 1, 1 - 2 * y / size.height_, z},
            {},
            {0, 0, 1}
        };
    };
    // Offset the triangles between sample centers. Their overlap checks blending and depth
    // while the uncovered background exposes incorrect alpha resolves.
    scene.Add(std::make_shared<Mesh>(
        std::make_shared<Geometry>(std::vector<Vertex>{
            vertex(7.25f, 65.4f, 0), vertex(56.65f, 62.15f, 0), vertex(32.35f, 8.3f, 0)
    }),
        MeshBasicMaterial{Color{1, 0, 0.25f, 1}}));
    MeshBasicMaterial translucent{
        Color{0, 1, 0.5f, 1}
    };
    translucent.opacity_ = 0.5f;
    scene.Add(std::make_shared<Mesh>(
        std::make_shared<Geometry>(std::vector<Vertex>{
            vertex(43.65f, 67.65f, 0.25f),
            vertex(104.35f, 53.2f, 0.25f),
            vertex(72.5f, 12.3f, 0.25f)}),
        translucent));
}

/**
 * @brief Match WebGL's display-space multisample resolve and reuse a retained scene in linear HDR.
 * @param renderer Native GPU used to compare the same edge in each output mode.
 */
void TestDisplayMsaa(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize       kSize{8, 8};
    constexpr OutputTransform kDisplay = OutputTransform::DisplaySrgb();
    constexpr OutputTransform kLinear{.srgb_ = true, .linear_hdr_ = true};
    Scene                     scene;
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.z_ = 3;
    ViewGroup  group;
    auto&      view = group.Add(SceneView{scene, camera});
    const auto mesh = std::make_shared<Mesh>(Geometry::Plane(1.125f, 2.0f));
    // The right edge cuts physical pixel four in half, independently of triangle winding.
    mesh->position_.Set(-0.4375f, 0, 0);
    scene.Add(mesh);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetPostEffects({});

    // A full-frame display resolve is already the export image, including on a later
    // compose-only call. Keep the backing key so sibling layouts can still borrow it.
    {
        Detail::Compositor planner;
        const auto&        paint = planner.Build(view, kSize, 1, {0, 0, 0, 1}, kDisplay);
        Expect(
            paint.HasRetainedOutput() && paint.passes_.size() == 1 &&
                paint.targets_[paint.output_target_].srgb_resolved_,
            "A full-size retained display resolve still scheduled a second pass");
        const auto image = paint.targets_[paint.output_target_].image_;
        planner.Finish(true);
        const auto& compose = planner.Build(view, kSize, 1, {0, 0, 0, 1}, kDisplay, false);
        Expect(
            compose.HasRetainedOutput() && compose.passes_.empty() &&
                compose.targets_[compose.output_target_].image_ == image,
            "Compose-only did not export the published display attachment");
        planner.Finish(true);
    }

    // Basic, and a PBR surface that produces the same white through emissive shading.
    MeshStandardMaterial lit;
    lit.emissive_ = {1, 1, 1, 1};
    const std::array<MeshMaterial, 2> materials{MeshBasicMaterial{}, lit};
    for (const auto& material : materials) {
        mesh->material_ = material;
        renderer.SetOutputTransform(kLinear);
        ExpectPixel(renderer.RenderToImage(view, kSize), 4, 4, {188, 188, 188, 255});

        renderer.SetOutputTransform(kDisplay);
        const auto image = renderer.RenderToImage(view, kSize);
        ExpectPixel(image, 4, 4, {128, 128, 128, 255});
        ExpectPixel(image, 3, 4, {255, 255, 255, 255});
        ExpectPixel(image, 5, 4, {0, 0, 0, 255});
        Expect(
            renderer.ComposeToImage(view, kSize).pixels_ == image.pixels_,
            "A display resolve was encoded a second time during compose-only");

        renderer.SetOutputTransform(kLinear);
        ExpectPixel(renderer.ComposeToImage(view, kSize), 4, 4, {128, 128, 128, 255});
        // The same retained image can become a translucent layer without repainting its Scene.
        view.SetFilters({ViewFilter::Opacity(0.5f)});
        ExpectPixel(renderer.ComposeToImage(group, kSize), 4, 4, {92, 92, 92, 255});
        view.SetFilters({});
    }

    // A thin opaque outline elsewhere in the scene must not change how triangle samples resolve.
    const auto outline = scene.CreateChild<Line>(
        std::make_shared<Geometry>(
            PrimitiveTopology::LINE_STRIP,
            std::vector<Vertex>{{{0.5f, 0.5f, 0}}, {{0.75f, 0.5f, 0}}, {{0.75f, 0.75f, 0}}}),
        MeshBasicMaterial{Color{1, 0, 0, 1}});
    renderer.SetOutputTransform(kDisplay);
    ExpectPixel(renderer.RenderToImage(view, kSize), 4, 4, {128, 128, 128, 255});
    scene.Remove(*outline);

    /*
     * Draw the complementary half of pixel four with a separate geometry
     * upload and a different pipeline. Both halves are opaque white. An
     * implicit resolve between the draws loses the first coverage mask
     * and leaves a gray seam even though the pixel has no uncovered sample.
     */
    const auto neighbor = scene.CreateChild<Mesh>(Geometry::Plane(0.875f, 2.0f), MeshBasicMaterial{});
    neighbor->position_.Set(0.5625f, 0, 0);
    ExpectPixel(renderer.RenderToImage(view, kSize), 4, 4, {255, 255, 255, 255});
    scene.Remove(*neighbor);

    // Cleared pixels skip forward shading and still need to receive the display transfer.
    renderer.SetOutputTransform(kDisplay);
    renderer.SetClearColor({0.25f, 0.5f, 0.75f, 1});
    ExpectPixel(renderer.RenderToImage(view, kSize), 5, 4, {137, 188, 225, 255});
    renderer.SetClearColor({0, 0, 0, 1});
    // A WebGL canvas encodes straight RGB before applying source alpha. Half coverage over
    // opaque black should halve the display codes for 0.25, 0.50 and 0.75 linear intensity.
    {
        Scene layer;
        layer.SetMsaaSamples(4);
        MeshBasicMaterial tint{Color{0.25f, 0.5f, 0.75f, 1}};
        tint.transparent_ = true;
        tint.opacity_     = 0.5f;
        layer.CreateChild<Mesh>(Geometry::Plane(2, 2), tint);
        ExpectPixel(renderer.RenderToImage(layer, camera, kSize), 3, 4, {69, 94, 113, 255});
    }
    // Raster output metadata must preserve the orthographic depth reconstruction for fog.
    scene.fog_ = Fog{
        {0, 0, 1, 1},
        2, 4
    };
    const auto fogged = renderer.RenderToImage(view, kSize);
    ExpectPixel(fogged, 3, 4, {128, 128, 255, 255});
    ExpectPixel(fogged, 4, 4, {64, 64, 128, 255});
    scene.fog_ = std::monostate{};

    renderer.SetTransparentBackground(true);
    const auto transparent = renderer.RenderToImage(view, kSize);
    renderer.SetOutputTransform({.srgb_ = true});
    Expect(
        renderer.RenderToImage(view, kSize).pixels_ == transparent.pixels_,
        "Display resolve changed premultiplied coverage on a transparent surface");

    // Zero exposure makes every material sample black while a direct WebGL-style clear keeps
    // its encoded color. Pixel four straddles the boundary and averages the two display values.
    constexpr OutputTransform kForwardNeutral{
        .tone_mapping_ = ToneMapping::NEUTRAL, .exposure_ = 0,
        .srgb_ = true, .srgb_before_resolve_ = true};
    scene.background_ = Color{0.25f, 0.5f, 0.75f, 1};
    renderer.SetOutputTransform(kForwardNeutral);
    const auto retained = renderer.RenderToImage(view, kSize);

    // The private raster replaces the final image and needs no fullscreen shader pass.
    Detail::Compositor planner;
    const auto& plan = planner.Build(
        view, kSize, 1, {}, kForwardNeutral, true, {}, false, false, true);
    const auto* raster = plan.passes_.size() == 1
        ? std::get_if<Detail::DrawPass>(&plan.passes_.front()) : nullptr;
    Expect(plan.output_target_ != 0 && raster &&
               raster->target_ == plan.output_target_ && plan.OutputSize() == kSize &&
               !plan.targets_[plan.output_target_].image_,
           "Standalone MSAA did not resolve directly to the transient output");
    planner.Finish(false);

    for (const auto& material : materials) {
        mesh->material_ = material;
        const auto direct = renderer.RenderToImage(scene, camera, kSize);
        ExpectPixel(direct, 3, 4, {0, 0, 0, 255});
        ExpectPixel(direct, 4, 4, {69, 94, 112, 255});
        ExpectPixel(direct, 5, 4, {137, 188, 225, 255});
    }
    Expect(renderer.ComposeToImage(view, kSize).pixels_ == retained.pixels_,
           "Standalone tone mapping overwrote the retained linear View");

    // The one-sample canvas can write the same forward colors directly.
    scene.SetMsaaSamples(1);
    const auto singleSample = renderer.RenderToImage(scene, camera, kSize);
    ExpectPixel(singleSample, 3, 4, {0, 0, 0, 255});
    ExpectPixel(singleSample, 5, 4, {137, 188, 225, 255});
    scene.SetMsaaSamples(4);

    // With fog in use, the standalone call must preserve the ordinary linear composition.
    scene.fog_ = Fog{{0, 0, 1, 1}, 2, 4};
    const auto linearFog = renderer.RenderToImage(view, kSize);
    Expect(renderer.RenderToImage(scene, camera, kSize).pixels_ == linearFog.pixels_,
           "Standalone Neutral replaced the linear fog path");

    // An identity filter forces the explicit composition of the same premultiplied
    // paint. Use odd dimensions to exercise the sampling grid of the removed pass.
    constexpr PixelSize kOddSize{9, 7};
    scene.background_.reset();
    scene.fog_ = std::monostate{};
    renderer.SetOutputTransform({});
    const auto directLinear = renderer.RenderToImage(view, kOddSize);
    Expect(
        renderer.ComposeToImage(view, kOddSize).pixels_ == directLinear.pixels_,
        "Direct linear readback changed the retained View");
    view.SetFilters({ViewFilter::Grayscale(0)});
    Expect(
        renderer.ComposeToImage(view, kOddSize).pixels_ == directLinear.pixels_,
        "Direct linear output disagreed with explicit identity composition");
    view.SetFilters({});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
}

/**
 * @brief Compare four-sample geometry coverage across display and linear HDR output paths.
 * @param renderer Native GPU used to draw the same diagonal edge in each format.
 * @return Linear resolve encoded as RGBA8 for cross-backend comparison.
 */
XOS::Nerion::Image TestHdrMsaaCoverage(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize       kSize{32, 24};
    constexpr Color           kBlack{0, 0, 0, 1};
    constexpr OutputTransform kDisplay = OutputTransform::DisplaySrgb();
    constexpr OutputTransform kLinear{.linear_hdr_ = true};
    Scene                     scene;
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-1, 1, 0.75f, -0.75f, 0.1f, 10};
    camera.position_.z_ = 3;
    const auto plane    = scene.CreateChild<Mesh>(Geometry::Plane(1.1f, 0.9f));
    plane->rotation_.z_ = 0.37f;
    plane->position_.x_ = 0.04f;
    const SceneView view{scene, camera};
    renderer.SetClearColor(kBlack);
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform(kDisplay);
    const auto display = renderer.RenderToImage(view, kSize);
    // Only black and white enter the resolve, so a pixel measures coverage in either space.
    scene.mirrored_msaa_ = true;
    /*
     * A private canvas may read its multisample color in a second pass.
     * Verify the planner selects it without changing the retained View.
     */
    Detail::Compositor planner;
    const auto& plan = planner.Build(view, kSize, 1, kBlack, kDisplay, true, {}, false, false, true);
    Expect(plan.targets_[plan.output_target_].canvas_average_, "Missing private canvas resolve");
    planner.Finish(false);
    const auto canvas = renderer.RenderToImage(scene, camera, kSize);
    Expect(std::ranges::equal(canvas.pixels_, display.pixels_,
               [](auto a, auto b) { return std::abs(int(a) - int(b)) <= 1; }),
           "Explicit resolve changed four-sample coverage");
    renderer.SetOutputTransform(kLinear);
    const auto linear = renderer.RenderToImage(view, kSize);
    Expect(
        std::ranges::any_of(
            linear.pixels_,
            [](auto channel) {
                return (channel >= 63 && channel <= 65) || (channel >= 190 && channel <= 192);
            }) &&
            std::ranges::equal(
                display.pixels_,
                linear.pixels_,
                [](auto a, auto b) { return std::abs(int(a) - int(b)) <= 1; }),
        "Linear HDR and the WebGL display path did not use the same four-sample coverage");
    scene.mirrored_msaa_ = false;
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == linear.pixels_,
        "Changing the scene's sample grid discarded the last published image");
    renderer.SetOutputTransform({});
    return linear;
}

/**
 * @brief Reuse one geometry across meshes and verify the next draw uses the new GPU streams.
 * @param renderer Native GPU used to paint two meshes sharing the edited attributes.
 */
void TestSharedGeometryEdits(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{64, 32};
    constexpr Color     kBlack{0, 0, 0, 1};
    constexpr TextureSampling kNearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_ = TextureSampling::Filter::NEAREST};
    const auto texture = std::make_shared<const Texture>(
        Image{{2, 1}, {255, 0, 0, 255, 0, 0, 255, 255}}, TextureColorSpace::LINEAR, kNearest);
    const auto geometry = Geometry::Plane(0.5f, 0.5f);
    MeshBasicMaterial material;
    material.map_ = texture;
    Scene scene;
    scene.CreateChild<Mesh>(geometry, material)->position_.x_ = -0.8f;
    scene.CreateChild<Mesh>(geometry, material)->position_.x_ = 0.8f;
    OrthographicCamera camera{-2, 2, 1, -1, 0.1f, 10};
    camera.position_.z_ = 3;
    renderer.SetClearColor(kBlack);
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});

    // Render both owners with a single texture coordinate, then move the shared vertices
    // and sample the other texel. The second frame must use both edits without replacing meshes.
    std::array<Vec2, 4> uvs;
    uvs.fill({0.25f, 0.5f});
    geometry->SetUVs(uvs);
    const auto first = renderer.RenderToImage(scene, camera, kSize);
    ExpectPixel(first, 19, 16, {255, 0, 0, 255});
    ExpectPixel(first, 44, 16, {255, 0, 0, 255});

    std::array<Vec3, 4> positions;
    for (std::size_t index = 0; index < positions.size(); ++index) {
        positions[index] = geometry->Vertices()[index].position_;
        positions[index].y_ += 0.5f;
    }
    geometry->SetPositions(positions);
    uvs.fill({0.75f, 0.5f});
    geometry->SetUVs(uvs);
    const auto changed = renderer.RenderToImage(scene, camera, kSize);
    ExpectPixel(changed, 19, 8, {0, 0, 255, 255});
    ExpectPixel(changed, 44, 8, {0, 0, 255, 255});
    ExpectPixel(changed, 19, 16, {0, 0, 0, 255});
    ExpectPixel(changed, 44, 16, {0, 0, 0, 255});
}

/**
 * @brief Compare single-sample and hardware-resolved transparent 3D Views.
 * @param renderer Native device under regression.
 * @return Stacked single-sample and four-sample reference images.
 */
XOS::Nerion::Image TestSceneMsaa(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    TestDisplayMsaa(renderer);
    static_cast<void>(TestHdrMsaaCoverage(renderer));
    TestSharedGeometryEdits(renderer);
    constexpr PixelSize size{112, 80};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.z_ = 3;
    AddCoverageTriangles(scene, size);
    SceneView  view{scene, camera};
    const auto single = renderer.RenderToImage(view, size);
    scene.SetMsaaSamples(4);
    const auto multiple = renderer.RenderToImage(view, size);
    ExpectPixel(multiple, 1, 1, {0, 0, 0, 0});
    ExpectPixel(multiple, 32, 42, {255, 0, 64, 255});
    ExpectPixel(multiple, 75, 45, {0, 128, 64, 128});
    unsigned partial = 0;
    for (std::size_t i = 3; i < multiple.pixels_.size(); i += 4) {
        const auto alpha = multiple.pixels_[i];
        partial += alpha > 1 && alpha < 254 && std::abs(int(alpha) - 128) > 1;
        Expect(
            multiple.pixels_[i - 3] <= alpha + 1 && multiple.pixels_[i - 2] <= alpha + 1 &&
                multiple.pixels_[i - 1] <= alpha + 1,
            "MSAA resolve broke premultiplied transparent coverage");
    }
    Expect(partial > 50, "Four samples did not produce fractional alpha coverage");

    // Override the same View without rerasterizing its already published image.
    view.SetMsaaSamples(1);
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == multiple.pixels_,
        "Changing the sample request discarded the retained View before repaint");
    Expect(
        renderer.RenderToImage(view, size).pixels_ == single.pixels_,
        "A one-sample View override did not disable MSAA");
    view.SetMsaaSamples(std::nullopt);
    Expect(
        renderer.RenderToImage(view, size).pixels_ == multiple.pixels_,
        "Returning to the inherited sample request changed the resolved image");

    // Bokeh still uses its single-sample depth attachment when the Scene requests MSAA.
    scene.SetPostEffects({PostEffect::Bokeh(2.5f, 0.03f, 0.08f)});
    const auto bokeh = renderer.RenderToImage(view, size);
    view.SetMsaaSamples(1);
    Expect(
        bokeh.pixels_ == renderer.RenderToImage(view, size).pixels_,
        "Depth-based postprocessing did not retain the single-sample path");
    renderer.SetTransparentBackground(false);

    // Exercise a separate resolve at opaque capture and preserve the sample depth for glass.
    TestTransmission(renderer, 4);
    Image sheet{
        {size.width_, 2 * size.height_},
        single.pixels_
    };
    sheet.pixels_.insert(sheet.pixels_.end(), multiple.pixels_.begin(), multiple.pixels_.end());
    std::cout << "Scene MSAA coverage, alpha, retained Views, Bokeh and transmission passed\n";
    return sheet;
}

/**
 * @brief Check mesh and point alpha-to-coverage against depth-tested background samples.
 * @param renderer Native device rendering the same four rows as the WebGL reference.
 * @param output Optional diagnostic sheet retained even when edge coverage differs.
 * @return Hard clip, smoothed clip, textured cutout and PBR cutout at four samples.
 */
XOS::Nerion::Image TestAlphaToCoverage(
    XOS::Nerion::Isolated& renderer, const std::filesystem::path& output = {}) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{96, 64};
    constexpr float     kCutoff = 0.474f;
    Scene               scene;
    scene.SetMsaaSamples(4);
    scene.local_clipping_enabled_ = true;
    const auto        geometry    = Geometry::Plane(4, 3);
    MeshBasicMaterial clipped{
        {1, 0, 0, 1}
    };
    clipped.clipping_.SetPlanes(std::array{
        ClippingPlane{{1, 0.27f, 0}, -0.021f}
    });
    const auto foreground    = std::make_shared<Mesh>(geometry, clipped);
    foreground->position_.z_ = 0.4f;
    scene.Add(foreground);
    // Submit the opaque backdrop later so only the uncovered depth samples admit its color.
    const auto background = std::make_shared<Mesh>(
        geometry,
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    background->position_.z_  = -0.4f;
    background->render_order_ = 1;
    scene.Add(background);

    std::vector<std::uint8_t> ramp(16 * 4, 255);
    for (unsigned x = 0; x < 16; ++x) {
        ramp[x * 4 + 3] = static_cast<std::uint8_t>(17 * x);
    }
    const auto        texture = std::make_shared<Texture>(Image{16, 1, std::move(ramp)});
    MeshBasicMaterial cutout{
        {1, 0, 0, 1},
        texture
    };
    cutout.alpha_to_coverage_   = true;
    cutout.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    cutout.unlit_.alpha_cutoff_ = kCutoff;
    MeshStandardMaterial lit;
    lit.color_                  = {0, 0, 0, 1};
    lit.emissive_               = {1, 0, 0, 1};
    lit.map_                    = texture;
    lit.alpha_test_             = kCutoff;
    lit.alpha_to_coverage_      = true;
    auto smoothed               = clipped;
    smoothed.alpha_to_coverage_ = true;
    const std::array<MeshMaterial, 4> materials{clipped, smoothed, cutout, lit};

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 12};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const SceneView view{scene, camera};
    Image           sheet{
                  {kSize.width_, 4 * kSize.height_},
                  {}
    };
    std::array<unsigned, 4> mixedPixels{};
    for (std::size_t row = 0; row < materials.size(); ++row) {
        foreground->material_ = materials[row];
        const auto image      = renderer.RenderToImage(view, kSize);
        ExpectPixel(image, 8, 32, {0, 0, 255, 255});
        ExpectPixel(image, 85, 32, {255, 0, 0, 255});
        unsigned mixed = 0;
        for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
            const int red  = image.pixels_[i];
            const int blue = image.pixels_[i + 2];
            // A coverage edge retains full red or blue per sample. Multiplying both RGB
            // and the native coverage by alpha would make the resolved edge too dark.
            Expect(
                std::abs(red + blue - 255) <= 2,
                "Coverage edge lost background or foreground color");
            /*
             * Both textured cutouts have reached full coverage on this side
             * of the ramp. Their internal triangle boundary must remain invisible.
             */
            if (row >= 2 && (i / 4) % kSize.width_ >= 52) {
                Expect(red == 255, "A triangle edge incorrectly reduced texture alpha coverage");
            }
            mixed += red > 1 && blue > 1;
        }
        mixedPixels[row] = mixed;
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    if (!output.empty()) {
        WritePpm(sheet, output);
    }
    for (std::size_t row = 0; row < mixedPixels.size(); ++row) {
        const auto mixed = mixedPixels[row];
        if (row == 0 ? mixed != 0 : mixed <= 12) {
            throw std::runtime_error("Unexpected fractional depth coverage in row " +
                                     std::to_string(row) + ", mixed pixels " + std::to_string(mixed));
        }
    }
    // Blended coverage stays premultiplied when the view will later be composed over UI.
    scene.Remove(*background);
    foreground->material_              = smoothed;
    foreground->material_.transparent_ = true;
    renderer.SetTransparentBackground(true);
    const auto transparent     = renderer.RenderToImage(view, kSize);
    unsigned   fractionalAlpha = 0;
    for (std::size_t i = 0; i < transparent.pixels_.size(); i += 4) {
        const int alpha = transparent.pixels_[i + 3];
        Expect(transparent.pixels_[i] <= alpha + 1, "Blended coverage broke premultiplied color");
        fractionalAlpha += alpha > 1 && alpha < 254;
    }
    Expect(fractionalAlpha > 12, "The blended coverage View lost transparent antialiasing");
    renderer.SetTransparentBackground(false);

    /*
     * An opaque point sprite reads green from its alpha map. Both colors must
     * contribute to interior pixels when half the samples write point depth.
     */
    scene.Remove(*foreground);
    scene.Add(background);
    PointsMaterial pointMaterial;
    pointMaterial.color_             = {1, 0, 0, 1};
    pointMaterial.size_              = 32;
    pointMaterial.size_attenuation_  = false;
    pointMaterial.alpha_to_coverage_ = true;
    pointMaterial.alpha_map_         = std::make_shared<Texture>(Image{
        1, 1, {0, 128, 0, 255}
    });
    const auto cloud                 = scene.CreateChild<Points>(
        std::make_shared<const Geometry>(std::vector<PointVertex>{{{0, 0, 0.4f}}}), pointMaterial);
    const auto pointColor = ReadPixel(renderer.RenderToImage(view, kSize), 48, 32);
    Expect(
        pointColor[0] >= 63 && pointColor[2] >= 63 &&
            std::abs(pointColor[0] + pointColor[2] - 255) <= 2,
        "Point sprite alpha did not select multisample color and depth");
    cloud->material_.alpha_to_coverage_ = false;
    ExpectPixel(renderer.RenderToImage(view, kSize), 48, 32, {255, 0, 0, 255});

    /*
     * A green alpha ramp crosses both triangles of the sprite. Its fully
     * covered side must stay opaque across their shared edge.
     */
    std::vector<std::uint8_t> pointTexels(16 * 4, 255);
    for (unsigned x = 0; x < 16; ++x) {
        pointTexels[x * 4 + 1] = static_cast<std::uint8_t>(17 * x);
    }
    cloud->material_.alpha_map_ = std::make_shared<Texture>(Image{16, 1, std::move(pointTexels)});
    cloud->material_.alpha_to_coverage_ = true;
    cloud->material_.alpha_test_        = kCutoff;
    const auto pointRamp                = renderer.RenderToImage(view, kSize);
    for (unsigned y = 20; y <= 43; ++y) {
        for (unsigned x = 53; x <= 61; ++x) {
            ExpectPixel(pointRamp, x, y, {255, 0, 0, 255});
        }
    }
    std::cout << "Four-sample clipping and mesh/point alpha-to-coverage passed\n";
    return sheet;
}

/**
 * @brief Verify stochastic mesh coverage and depth on a shared single-sample target.
 * @param renderer Native device under test.
 * @param normalOutput Select the normal material rows for backend comparison.
 * @return Normal material rows or the existing Three.js coverage comparison sheet.
 */
XOS::Nerion::Image TestAlphaHash(XOS::Nerion::Isolated& renderer, bool normalOutput = false) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{96, 64};
    Scene               scene;
    const auto          plane = Geometry::Plane(4, 3);
    /*
     * A compensated position Morph keeps the surface in the same pixel footprint.
     * Its hash must remain attached to the undeformed mesh coordinates.
     */
    constexpr float kMorphShift = 0.5f;
    MorphTarget     shift;
    shift.positions_.assign(plane->Vertices().size(), Vec3{kMorphShift, 0, 0});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>{plane->Vertices().begin(), plane->Vertices().end()},
        std::vector<std::uint32_t>{plane->Indices().begin(), plane->Indices().end()},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{std::move(shift)});
    MeshBasicMaterial basic{
        {1, 0, 0, 1}
    };
    basic.alpha_hash_        = true;
    basic.opacity_           = 0.35f;
    const auto foreground    = std::make_shared<Mesh>(geometry, basic);
    foreground->position_.z_ = 0.4f;
    scene.Add(foreground);
    const auto background = std::make_shared<Mesh>(
        plane,
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    background->position_.z_              = -0.4f;
    background->render_order_             = 1;
    background->material_.allow_override_ = false;
    scene.Add(background);

    // Emission gives the lit shader an exact reference color without adding a light.
    MeshStandardMaterial lit;
    lit.color_        = {0, 0, 0, 1};
    lit.emissive_     = {1, 0, 0, 1};
    lit.alpha_hash_   = true;
    lit.opacity_      = 0.65f;
    auto textured     = basic;
    textured.opacity_ = 1.0f;
    textured.map_     = std::make_shared<Texture>(Image{
        1, 1, {255, 255, 255, 128}
    });
    auto full         = basic;
    full.opacity_     = 1.0f;
    auto empty        = basic;
    empty.opacity_    = 0.0f;
    // A uniform fade below alpha test must reject all fragments before writing depth.
    auto masked                 = basic;
    masked.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    masked.unlit_.alpha_cutoff_ = 0.4f;
    const std::array<MeshMaterial, 6> materials{basic, lit, textured, full, empty, masked};
    constexpr std::array<double, 6>   kExpected{0.35, 0.65, 128.0 / 255.0, 1, 0, 0};

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 12};
    // Stay away from exact hash cell boundaries on the orthographic pixel grid.
    camera.position_ = {0.00035f, 0.00061f, 4};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const SceneView view{scene, camera};
    Image           sheet{
                  {kSize.width_, kSize.height_ * static_cast<unsigned>(materials.size())},
                  {}
    };
    std::array<unsigned, 4> mixedPixels{};
    for (std::size_t row = 0; row < materials.size(); ++row) {
        foreground->material_ = materials[row];
        Expect(!foreground->material_.Transparent(), "Hashed mesh entered the transparent queue");
        const auto image    = renderer.RenderToImage(view, kSize);
        unsigned   retained = 0;
        for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
            const int red  = image.pixels_[i];
            const int blue = image.pixels_[i + 2];
            // A surviving fragment blocks the late backdrop and retains full RGB and alpha.
            Expect((red == 255 || red == 0) && red + blue == 255 && image.pixels_[i + 3] == 255,
                   "Hashed fragments failed to write opaque color or depth");
            retained += red == 255;
        }
        const double coverage  = double(retained) / (kSize.width_ * kSize.height_);
        const double tolerance = row < 3 ? 0.025 : 0.0;
        Expect(std::abs(coverage - kExpected[row]) <= tolerance, "Hashed alpha coverage changed");
        if (row < 2) {
            /*
             * Exercise both unlit and lit deformed vertex entry points against
             * the rigid result before proceeding to the next material.
             */
            foreground->SetMorphWeight(0, 1.0f);
            foreground->position_.x_ = -kMorphShift;
            const auto deformed = renderer.RenderToImage(view, kSize);
            Expect(deformed.pixels_ == image.pixels_, "Morph moved the mesh's authored alpha hash");
            foreground->SetMorphWeight(0, 0.0f);
            foreground->position_.x_ = 0.0f;
        }
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }

    /*
     * The normal program should choose the same depth writers as Basic when opacity
     * and tint alpha produce the same coverage. Run both normal shader entry points.
     */
    MeshNormalMaterial normal;
    normal.alpha_hash_       = true;
    normal.opacity_          = 0.7f;
    normal.color_.a_         = 0.5f;
    auto mappedNormal        = normal;
    mappedNormal.normal_map_ = std::make_shared<Texture>(Image{
        1, 1, {190, 128, 238, 255}
    });
    const std::array<MeshMaterial, 2> normalMaterials{normal, mappedNormal};

    /*
     * Preserve the original Basic and Standard sheet layout for the Three.js comparison.
     */
    Image normalSheet{
        {kSize.width_, kSize.height_ * static_cast<unsigned>(normalMaterials.size())}, {}};
    for (const auto& material : normalMaterials) {
        foreground->material_ = material;
        const auto image      = renderer.RenderToImage(view, kSize);

        /*
         * A blue pixel has no foreground depth. Visible normals have a nonzero red channel
         * in both fixtures, regardless of their encoded value or output alpha.
         */
        for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
            Expect(
                (image.pixels_[i] > 0) == (sheet.pixels_[i] > 0),
                "Normal material changed the stochastic depth mask");
        }
        foreground->SetMorphWeight(0, 1.0f);
        foreground->position_.x_ = -kMorphShift;
        const auto deformed      = renderer.RenderToImage(view, kSize);
        Expect(deformed.pixels_ == image.pixels_, "Morph moved the normal material's alpha hash");
        foreground->SetMorphWeight(0, 0.0f);
        foreground->position_.x_ = 0.0f;

        /*
         * The override packet must preserve the same mask without replacing the depth probe.
         */
        foreground->material_ = full;
        scene.SetOverrideMaterial(material);
        Expect(
            renderer.RenderToImage(view, kSize).pixels_ == image.pixels_,
            "Scene override changed the normal material's alpha hash");
        scene.override_material_.reset();
        normalSheet.pixels_.insert(
            normalSheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    std::cout << "Hashed alpha retained depth, expected coverage and the Morph noise grid\n";
    if (normalOutput) {
        return normalSheet;
    }
    return sheet;
}

/**
 * @brief Verify independent baked illumination, AO, and green-channel coverage on basic meshes.
 * @param renderer Native device used for the color and depth assertions.
 * @return Packed fixture rows for the Three.js MeshBasicMaterial comparison.
 */
XOS::Nerion::Image TestBasicMaps(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{96, 64};
    constexpr Color     kBackdrop{0, 0, 1, 1};
    const auto          plane = Geometry::Plane(4, 3);
    std::vector<Geometry::SecondaryUv> alternate;
    for (const auto& vertex : plane->Vertices()) {
        const auto uv = vertex.uv_;
        // Bake along reversed U and modulate along V to detect any shared UV binding.
        alternate.push_back({Vec2{1 - uv.x_, uv.y_}, Vec2{uv.y_, uv.x_}, Vec2{}});
    }
    const auto geometry = std::make_shared<Geometry>(
        std::vector<Vertex>{plane->Vertices().begin(), plane->Vertices().end()},
        std::vector<std::uint32_t>{plane->Indices().begin(), plane->Indices().end()},
        std::vector<SkinVertex>{}, std::vector<MorphTarget>{}, std::move(alternate));
    const auto texture = [](std::vector<std::uint8_t> bytes, TextureColorSpace space) {
        return std::make_shared<Texture>(
            Image{{2, 1}, std::move(bytes)}, space,
            TextureSampling{TextureSampling::Filter::NEAREST, TextureSampling::Filter::NEAREST});
    };
    MeshBasicMaterial plain{{1, 1, 1, 1}};
    plain.map_ = texture({255, 255, 255, 204, 255, 255, 255, 255}, TextureColorSpace::LINEAR);
    auto lit   = plain;
    lit.unlit_.light_map_ = Texture::WithCoordinates(
        texture({64, 141, 230, 255, 210, 60, 95, 255}, TextureColorSpace::SRGB),
        {1, {0.07f, 0}});
    lit.unlit_.light_map_intensity_ = 2.2f;
    auto modulated = lit;
    modulated.unlit_.ao_map_ = Texture::WithCoordinates(
        texture({42, 252, 19, 255, 200, 30, 245, 255}, TextureColorSpace::LINEAR),
        {2, {0.08f, 0}});
    modulated.unlit_.ao_map_intensity_ = 0.75f;
    auto aoOnly = modulated;
    aoOnly.unlit_.light_map_.reset();
    auto dark = modulated;
    dark.unlit_.light_map_intensity_ = 0;
    auto cutout = modulated;
    cutout.unlit_.alpha_map_ = Texture::WithCoordinates(
        texture({255, 40, 207, 0, 10, 210, 243, 0}, TextureColorSpace::LINEAR),
        {0, {0.04f, 0}});
    cutout.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    cutout.unlit_.alpha_cutoff_ = 0.5f;
    auto blend = cutout;
    blend.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::TEXTURE_ALPHA;
    blend.opacity_           = 0.65f;
    auto control = plain;
    control.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
    const std::array materials{control, lit, modulated, aoOnly, dark, cutout, blend};

    Scene scene;
    const auto backdrop     = std::make_shared<Mesh>(plane, MeshBasicMaterial{kBackdrop});
    const auto foreground   = std::make_shared<Mesh>(geometry, control);
    const auto sceneLight   = std::make_shared<DirectionalLight>(Color{1, 0.23f, 0.6f, 1}, 20);
    sceneLight->position_   = {0, 0, 3};
    foreground->position_  = {0, 0, 0.5f};
    scene.Add(backdrop);
    scene.Add(foreground);
    scene.Add(sceneLight);
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 12};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});

    Image sheet{{kSize.width_, kSize.height_ * static_cast<unsigned>(materials.size())}, {}};
    std::array<unsigned, 4> mixedPixels{};
    for (std::size_t row = 0; row < materials.size(); ++row) {
        foreground->material_ = materials[row];
        const auto image      = renderer.RenderToImage(view, kSize);
        if (row == 4) {
            ExpectPixel(image, 20, 16, {0, 0, 0, 255}, 0);
        } else if (row == 5) {
            ExpectPixel(image, 20, 16, {0, 0, 255, 255}, 0);
            Expect(ReadPixel(image, 76, 16)[2] < 200, "Green alpha map rejected its high texel");
        } else if (row == 6) {
            Expect(ReadPixel(image, 20, 16)[2] > ReadPixel(image, 76, 16)[2],
                   "Green alpha map did not attenuate the blend");
        }
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    foreground->material_ = modulated;
    sceneLight->visible_  = false;
    const auto unlit      = renderer.RenderToImage(view, kSize);
    Expect(std::equal(unlit.pixels_.begin(), unlit.pixels_.end(),
                      sheet.pixels_.begin() + 2 * unlit.pixels_.size()),
           "Direct lighting changed baked unlit shading");

    /*
     * The native batch must preserve independent AO, light and alpha coordinates as well
     * as instance tint. Use the same placements as separate commands for the reference.
     */
    foreground->visible_ = false;
    const auto batch = std::make_shared<InstancedMesh>(geometry, cutout, 2);
    std::array<std::shared_ptr<InstancedMesh>, 2> singles;
    for (std::size_t index = 0; index < batch->Count(); ++index) {
        auto model = batch->GetMatrixAt(index);
        model[0] = model[5] = 0.25f;
        model[12] = index == 0 ? -0.75f : 0.75f;
        model[14] = 0.5f;
        const Vec3 tint = index == 0 ? Vec3{1, 0.5f, 0.75f} : Vec3{0.5f, 1, 0.5f};
        batch->SetMatrixAt(index, model);
        batch->SetColorAt(index, tint);
        singles[index] = std::make_shared<InstancedMesh>(geometry, cutout, 1);
        singles[index]->SetMatrixAt(0, model);
        singles[index]->SetColorAt(0, tint);
        scene.Add(singles[index]);
    }
    const auto separate = renderer.RenderToImage(view, kSize);
    for (const auto& single : singles) {
        single->visible_ = false;
    }
    scene.Add(batch);
    const auto combined = renderer.RenderToImage(view, kSize);
    const auto stats    = renderer.LastMeshInstanceStats();
    Expect(stats.placements_ == 2 && stats.draw_calls_ == 1 &&
               separate.pixels_ == combined.pixels_,
           "Batching changed Basic maps, coverage, or instance tint");
    std::cout << "Basic baked light, AO, UV selection and independent alpha passed\n";
    return sheet;
}

/**
 * @brief Verify classic maps and combined Standard coverage, optics and vertex height.
 * @param renderer Native backend under comparison.
 * @return Stacked images of Phong, Lambert, glossy Phong and layered Standard.
 */
XOS::Nerion::Image TestLitSurfaceMaps(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize                kSize{64, 64};
    constexpr Pixel                    kClear{0, 0, 0, 0};
    const auto                         plane = Geometry::Plane(1.5f, 1.5f);
    std::vector<Geometry::SecondaryUv> alternate;
    for (const auto& vertex : plane->Vertices()) {
        /*
         * Use a reversed channel for Alpha and gloss, and a distinct channel for baked
         * light. The visible left half depends on selecting the authored UV for each map.
         */
        const auto uv = vertex.uv_;
        alternate.push_back({
            Vec2{1 - uv.x_, uv.y_},
            uv, Vec2{}
        });
    }
    const auto geometry = std::make_shared<Geometry>(
        std::vector<Vertex>{plane->Vertices().begin(), plane->Vertices().end()},
        std::vector<std::uint32_t>{plane->Indices().begin(), plane->Indices().end()},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::move(alternate));
    const auto texture = [](std::vector<std::uint8_t> rgba) {
        return std::make_shared<Texture>(
            Image{
                {2, 1},
                std::move(rgba)
        },
            TextureColorSpace::LINEAR,
            TextureSampling{TextureSampling::Filter::NEAREST, TextureSampling::Filter::NEAREST});
    };
    const auto alpha =
        Texture::WithCoordinates(texture({255, 0, 255, 255, 255, 255, 255, 0}), {.channel_ = 1});
    const auto light =
        Texture::WithCoordinates(texture({128, 64, 32, 255, 32, 64, 128, 255}), {.channel_ = 2});
    const auto ao = texture({128, 0, 255, 255, 255, 0, 128, 255});

    Scene              scene;
    const auto         mesh = scene.CreateChild<Mesh>(geometry);
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 12};
    camera.position_.z_ = 3;
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const auto render = [&] { return renderer.RenderToImage(SceneView{scene, camera}, kSize); };
    Image      sheet{
             {kSize.width_, 4 * kSize.height_},
             {}
    };
    const auto record = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    const auto checkBaked = [&](auto material) {
        material.light_map_           = light;
        material.light_map_intensity_ = std::numbers::pi_v<float>;
        material.ao_map_              = ao;
        material.alpha_map_           = alpha;
        material.alpha_test_          = 0.5f;
        mesh->material_               = material;
        const auto image              = render();
        ExpectPixel(image, 16, 32, {64, 32, 16, 255}, 1);
        ExpectPixel(image, 48, 32, kClear, 0);
        record(image);
    };
    checkBaked(MeshPhongMaterial{});
    checkBaked(MeshLambertMaterial{});

    /*
     * A black diffuse surface reveals only direct Phong gloss. Use a red-channel mask
     * with identical green and alpha on both sides so either incorrect channel is visible.
     */
    const auto lamp    = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    lamp->position_.z_ = 4;
    MeshPhongMaterial glossy;
    glossy.color_     = {0, 0, 0, 1};
    glossy.specular_  = {0.8f, 0.8f, 0.8f, 1};
    glossy.shininess_ = 8;
    glossy.specular_map_ =
        Texture::WithCoordinates(texture({0, 255, 255, 255, 255, 255, 255, 255}), {.channel_ = 1});
    mesh->material_  = glossy;
    const auto gloss = render();
    Expect(ReadPixel(gloss, 16, 32)[0] > 40, "Phong gloss did not follow the red-channel map");
    ExpectPixel(gloss, 48, 32, {0, 0, 0, 255}, 0);
    record(gloss);

    /*
     * Distinct mask and anisotropy sources exercise the packed data path, while vertex
     * height, clearcoat and coating roughness use their own native bindings.
     */
    MeshStandardMaterial layered;
    layered.alpha_map_               = alpha;
    layered.alpha_test_              = 0.5f;
    layered.clearcoat_               = 0.7f;
    layered.clearcoat_roughness_map_ = ao;
    layered.anisotropy_              = 0.5f;
    layered.anisotropy_map_          = texture({255, 128, 255, 255, 128, 255, 255, 255});
    layered.displacement_map_        = std::make_shared<Texture>(Image{
               {1, 1},
               {255, 0, 0, 0}
    });
    layered.displacement_scale_      = 0.375f;
    layered.displacement_bias_       = 0.125f;
    mesh->material_                  = layered;
    PerspectiveCamera perspective{45, 0.1f, 12};
    perspective.position_.z_ = 3;
    const auto layeredView   = SceneView{scene, perspective};
    const auto displaced     = renderer.RenderToImage(layeredView, kSize);
    Expect(ReadPixel(displaced, 24, 32)[3] == 255, "Packed alpha removed the covered half");
    ExpectPixel(displaced, 40, 32, kClear, 0);
    record(displaced);

    mesh->material_.Standard()->displacement_map_.reset();
    const auto undisplaced = renderer.RenderToImage(layeredView, kSize);
    Expect(undisplaced.pixels_ != displaced.pixels_, "Lit height did not move geometry");
    mesh->position_.z_    = 0.5f;
    const auto translated = renderer.RenderToImage(layeredView, kSize);
    Expect(ShadowDifference(translated, displaced) <= 2,
           "Lit height changed the optical layers relative to equivalent geometry");
    std::cout << "Phong and Lambert maps, packed Standard alpha and layered height passed\n";
    return sheet;
}

/**
 * @brief Verify sample positions, transparent accumulation, retained depth and target reuse.
 * @param renderer Native device under regression.
 * @return Stacked orthographic and perspective sample patterns for comparison with Three.js.
 */
XOS::Nerion::Image TestSceneSsaa(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{112, 80};
    const std::array    settings{
        SsaaOptions{1},
        SsaaOptions{2},
        SsaaOptions{4, false},
        SsaaOptions{8},
        SsaaOptions{16},
        SsaaOptions{32}
    };
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    Scene              scene;
    OrthographicCamera ortho{-1, 1, 1, -1, 0.1f, 10};
    PerspectiveCamera  perspective{45, 0.1f, 10};
    ortho.position_.z_       = 3;
    perspective.position_.z_ = 3;
    ortho.LookAt(0, 0, 0);
    perspective.LookAt(0, 0, 0);
    AddCoverageTriangles(scene, size);
    SceneView  view{scene, ortho};
    const auto single = renderer.RenderToImage(view, size);
    Image      sheet{
             {size.width_, 8 * size.height_},
             {}
    };
    sheet.pixels_.reserve(single.pixels_.size() * 8);
    const auto append = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    for (const auto& options : settings) {
        // Capture each scene-level setting through the same retained View.
        scene.SetSsaa(options);
        append(renderer.RenderToImage(view, size));
    }
    const auto resolved = renderer.ComposeToImage(view, size);
    ExpectPixel(resolved, 1, 1, {0, 0, 0, 0});
    ExpectPixel(resolved, 32, 42, {255, 0, 64, 255});
    ExpectPixel(resolved, 75, 45, {0, 128, 64, 128});
    unsigned partial = 0;
    for (std::size_t index = 3; index < resolved.pixels_.size(); index += 4) {
        // A half-opacity interior is not an antialiased pixel. Count only fractional edges.
        const auto alpha = resolved.pixels_[index];
        partial += alpha > 1 && alpha < 254 && std::abs(int(alpha) - 128) > 1;
        Expect(
            resolved.pixels_[index - 3] <= alpha + 1 && resolved.pixels_[index - 2] <= alpha + 1 &&
                resolved.pixels_[index - 1] <= alpha + 1,
            "SSAA accumulation lost premultiplied coverage");
    }
    Expect(partial > 100, "The 32-sample pattern did not resolve the triangle edges");

    // Changing a View's requested samples must not invalidate its published color until repaint.
    view.SetSsaa(SsaaOptions{1});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == resolved.pixels_,
        "Changing SSAA discarded the retained View");
    Expect(
        renderer.RenderToImage(view, size).pixels_ == single.pixels_,
        "The SSAA View override did not disable supersampling");
    view.SetSsaa(std::nullopt);
    Expect(
        renderer.RenderToImage(view, size).pixels_ == resolved.pixels_,
        "Restoring the inherited sample count changed resolved coverage");
    SceneView perspectiveView{scene, perspective};
    perspectiveView.SetSsaa(SsaaOptions{8});
    append(renderer.RenderToImage(perspectiveView, size));
    perspectiveView.SetSsaa(SsaaOptions{32});
    append(renderer.RenderToImage(perspectiveView, size));

    // Two sequential same-size Views share one full-size sample target even with MSAA requested.
    scene.SetMsaaSamples(4);
    scene.SetSsaa(SsaaOptions{4, false});
    ViewGroup group;
    group.Add(SceneView{scene, ortho}).SetBounds({0, 0, 112, 80});
    group.Add(SceneView{scene, ortho}).SetBounds({112, 0, 112, 80});
    Detail::Compositor planner;
    const auto&        plan = planner.Build(group, {224, 80}, 1, {});
    Expect(
        plan.draws_.size() == 4 && plan.post_process_scratch_.size() == 1 &&
            plan.targets_[plan.post_process_scratch_.front()].hdr_ &&
            plan.targets_[plan.post_process_scratch_.front()].samples_ == 1 &&
            std::ranges::count_if(
                plan.passes_,
                [](const auto& pass) {
                    const auto* blend = std::get_if<Detail::CompositePass>(&pass);
                    return blend && blend->accumulate_;
                }) == 8,
        "SSAA did not reuse one linear single-sample target and each View's draw packets");
    const auto sharp = renderer.RenderToImage(view, size);
    view.SetPostEffects({PostEffect::Bokeh(6, 0.04f, 0.1f)});
    const auto blurred = renderer.RenderToImage(view, size);
    Expect(
        blurred.pixels_ != sharp.pixels_ &&
            renderer.ComposeToImage(view, size).pixels_ == blurred.pixels_,
        "Bokeh could not reuse centered depth from the supersampled View");
    renderer.SetTransparentBackground(false);
    TestTransmission(renderer, 1, SsaaOptions{4});
    TestShadowViewReuse(renderer, SsaaOptions{4});
    std::cout << "Scene SSAA sample levels, alpha, target reuse, Bokeh, glass and shadows passed\n";
    return sheet;
}

/**
 * @brief Exercise progressive and standalone AA and capture the matching r187 sample sequence.
 * @param renderer Native renderer used to evaluate retained coverage.
 * @return Eight frames spanning accumulation, convergence, fallback and restart.
 */
XOS::Nerion::Image TestSceneTaa(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{112, 80};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.z_ = 3;
    camera.LookAt(0, 0, 0);
    AddCoverageTriangles(scene, size);
    scene.SetTaa(TaaOptions{.samples_per_frame_ = 2});
    SceneView view{scene, camera};
    Image     sheet{
            {size.width_, 8 * size.height_},
            {}
    };
    const auto append = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    const auto first = renderer.RenderToImage(view, size);
    append(first);
    for (int update = 2; update <= 16; ++update) {
        // Updating without presenting advances TAA once. Each compose reads the published result.
        renderer.UpdateView(view, size);
        const auto layer = renderer.ComposeToImage(view, size);
        if ((update & (update - 1)) == 0) {
            append(layer);
        }
        Expect(
            renderer.ComposeToImage(view, size).pixels_ == layer.pixels_,
            "Compose-only advanced the scene's TAA history");
    }
    const auto converged = renderer.ComposeToImage(view, size);
    Expect(converged.pixels_ != first.pixels_, "Temporal jitter failed to accumulate coverage");
    const auto stable = renderer.RenderToImage(view, size);
    Expect(stable.pixels_ == converged.pixels_, "The 32-sample result changed after convergence");
    append(stable);

    // At 32 samples TAA matches the same spatial pattern with equal weights in one update.
    scene.SetTaa(std::nullopt);
    scene.SetSsaa(SsaaOptions{32, false});
    Expect(
        renderer.RenderToImage(view, size).pixels_ == converged.pixels_,
        "Temporal accumulation disagreed with the same ordered spatial samples");
    view.SetTaa(TaaOptions{4, false, false});
    append(renderer.RenderToImage(view, size));
    view.SetTaa(TaaOptions{4, true, false});
    append(renderer.RenderToImage(view, size));
    const auto beforePan = renderer.RenderToImage(view, size);
    camera.position_.x_  = 0.13f;
    camera.LookAt(0.13f, 0, 0);
    const auto afterPan = renderer.RenderToImage(view, size);
    Expect(
        beforePan.pixels_ != afterPan.pixels_, "Moving the camera did not change the static shot");
    SceneView fresh{scene, camera};
    fresh.SetTaa(TaaOptions{4, true, false});
    Expect(
        afterPan.pixels_ == renderer.RenderToImage(fresh, size).pixels_,
        "Moving the camera did not trigger a clean sample series");
    renderer.ResetPostProcessingHistory();
    Expect(
        renderer.RenderToImage(view, size).pixels_ == afterPan.pixels_,
        "Resetting renderer history did not restart the View's TAA");
    Expect(
        renderer.RenderToImage(view, {110, 78}).pixels_ ==
            renderer.RenderToImage(fresh, {110, 78}).pixels_,
        "Resizing the View did not restart the View's TAA");

    // Use the compositor's commit and abort path to check sample counts independently of pixels.
    Detail::Compositor planner;
    view.SetTaa(TaaOptions{16, true, false});
    const auto draws = [&] {
        const auto& frame = planner.Build(view, size, 1, {0, 0, 0, 0});
        return std::ranges::count_if(frame.passes_, [](const auto& pass) {
            return std::holds_alternative<Detail::DrawPass>(pass);
        });
    };
    Expect(draws() == 32, "Initial TAA must paint its SSAA seed and first interval");
    planner.Finish(false);
    Expect(draws() == 32, "An unsubmitted plan advanced TAA samples");
    planner.Finish(true);
    Expect(draws() == 16, "An accepted update did not advance TAA samples");
    planner.Finish(false, true);
    Expect(draws() == 32, "An interrupted history write was reused");
    planner.Finish(true);
    Expect(draws() == 16, "A restarted history did not advance from its new seed");
    planner.Finish(true);
    Expect(draws() == 0, "A converged static View still records scene draws");
    planner.Finish(true);
    view.ResetTaa();
    Expect(draws() == 32, "A per-View reset did not restart accumulation");
    planner.Finish(true);

    // Siblings should converge independently even when they share the same scene and scratch.
    ViewGroup group;
    auto&     left  = group.Add(SceneView{scene, camera});
    auto&     right = group.Add(SceneView{scene, camera});
    left.SetBounds({0, 0, 112, 80});
    right.SetBounds({112, 0, 112, 80});
    left.SetTaa(TaaOptions{32});
    right.SetTaa(TaaOptions{4});
    const auto both             = renderer.RenderToImage(group, {224, 80});
    const auto later            = renderer.RenderToImage(group, {224, 80});
    int        rightDifferences = 0;
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < size.width_; ++x) {
            ExpectPixel(later, x, y, ReadPixel(both, x, y), 0);
            rightDifferences +=
                ReadPixel(later, x + size.width_, y) != ReadPixel(both, x + size.width_, y);
        }
    }
    Expect(rightDifferences > 0, "A converged sibling stopped the other View from accumulating");

    // This later effect introduces a retained depth requirement and forces a new centered paint.
    view.ResetTaa();
    static_cast<void>(renderer.RenderToImage(view, size));
    const auto convergedSharp = renderer.RenderToImage(view, size);
    view.SetPostEffects({PostEffect::Bokeh(6, 0.04f, 0.1f)});
    static_cast<void>(renderer.RenderToImage(view, size));
    const auto finalBlur = renderer.RenderToImage(view, size);
    Expect(
        finalBlur.pixels_ != convergedSharp.pixels_ &&
            renderer.ComposeToImage(view, size).pixels_ == finalBlur.pixels_,
        "Bokeh could not sample the centered depth retained across TAA updates");
    renderer.SetTransparentBackground(false);
    std::cout << "Scene TAA progression, retained coverage, reset, convergence and Bokeh passed\n";
    return sheet;
}

/**
 * @brief Check that environment radiance reaches a scene without direct lights.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestEnvironment(XOS::Nerion::Isolated& renderer) {
    XOS::Nerion::Scene scene;
    renderer.SetClearColor({0, 0, 0, 1});
    XOS::Nerion::MeshStandardMaterial material;
    material.color_     = {0.5f, 0.5f, 0.5f, 1};
    material.metalness_ = 1;
    material.roughness_ = 0.3f;
    scene.Add(std::make_shared<XOS::Nerion::Mesh>(XOS::Nerion::Geometry::Box(), material));
    XOS::Nerion::PerspectiveCamera camera;
    const auto             unlit = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {32, 32});
    ExpectPixel(unlit, 16, 16, {0, 0, 0, 255});
    const std::array<float, 3> panorama{0.5f, 0.5f, 0.5f};
    scene.environment_ = XOS::Nerion::Environment::FromEquirectangular({1, 1}, panorama);
    const auto lit     = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {32, 32});
    Expect(ReadPixel(lit, 16, 16)[0] >= 45, "The metal did not reflect the HDR environment");
    scene.environment_intensity_ = 0;
    ExpectPixel(
        renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {32, 32}), 16, 16, {0, 0, 0, 255});
}

/**
 * @brief Verify directional HDR rotation, seamless filtering and independent sky blur.
 * @param renderer Renderer used for the cross-backend comparison.
 */
void TestDirectionalEnvironment(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});

    // Encode world X, Y and Z into separate channels. A smooth signal makes any face seam visible.
    constexpr PixelSize                               size{32, 16};
    constexpr float                                   pi = std::numbers::pi_v<float>;
    std::array<float, size.width_ * size.height_ * 3> panorama{};
    for (int y = 0; y < size.height_; ++y) {
        const float theta = pi * (y + 0.5f) / size.height_;
        const float ring  = std::sin(theta);
        for (int x = 0; x < size.width_; ++x) {
            const float phi     = 2 * pi * ((x + 0.5f) / size.width_ - 0.5f);
            const auto  pixel   = (y * size.width_ + x) * 3;
            panorama[pixel]     = 0.5f + 0.4f * ring * std::cos(phi);
            panorama[pixel + 1] = 0.5f + 0.4f * std::cos(theta);
            panorama[pixel + 2] = 0.5f + 0.4f * ring * std::sin(phi);
        }
    }

    // The center of the flat mirror reflects +Z when viewed from the default camera.
    Scene scene;
    scene.environment_ = Environment::FromEquirectangular(size, panorama);
    MeshStandardMaterial material;
    material.metalness_ = 1;
    material.roughness_ = 0;
    const auto mirror   = std::make_shared<Mesh>(Geometry::Box(), material);
    scene.Add(mirror);
    const PerspectiveCamera camera;
    const SceneView         view{scene, camera};
    const auto center  = [&] { return ReadPixel(renderer.RenderToImage(view, {33, 33}), 16, 16); };
    const auto forward = center();
    scene.environment_rotation_ = pi / 2;
    const auto left             = center();
    scene.environment_rotation_ = -pi / 2;
    const auto right            = center();
    /*
     * A positive Y rotation turns the panorama, not the reflected world
     * ray. A +Z mirror therefore sees -X at +pi/2, and +X at -pi/2.
     */
    Expect(
        forward[2] > forward[0] + 80 && left[2] > left[0] + 80 && right[0] > right[2] + 80,
        "Environment rotation did not select the expected cube direction");

    /*
     * The pitch of a level +Z mirror must select opposite poles on successive
     * frames and a full reset must restore the initial pixel exactly.
     */
    scene.SetEnvironmentRotation({pi / 2, 0, 0});
    const auto north = center();
    scene.SetEnvironmentRotation({-pi / 2, 0, 0});
    const auto south = center();
    scene.SetEnvironmentRotation({});
    Expect(north[1] > south[1] + 150 && center() == forward, "Stale or inverted IBL pitch");

    /*
     * Rotate across the edge between -X and +Z for a narrow and a broad lobe.
     */
    for (float roughness : {0.0f, 0.55f}) {
        mirror->material_.Standard()->roughness_ = roughness;
        scene.environment_rotation_              = pi / 4 - 0.002f;
        const auto before                        = center();
        scene.environment_rotation_              = pi / 4 + 0.002f;
        const auto after                         = center();
        Expect(
            std::abs(before[0] - after[0]) <= 2 && std::abs(before[1] - after[1]) <= 2 &&
                std::abs(before[2] - after[2]) <= 2,
            "Environment filtering introduced a visible cube face seam");
    }

    // The camera sees the mirror at the center and the rotated radiance direction at the corner.
    // Only the sky should change when its roughness changes.
    scene.background_environment_ = scene.environment_;
    const auto sharp              = renderer.RenderToImage(view, {33, 33});
    scene.background_blurriness_  = 1.0f;
    const auto blurred            = renderer.RenderToImage(view, {33, 33});
    Expect(
        ReadPixel(sharp, 0, 0) != ReadPixel(blurred, 0, 0),
        "Background blur did not select a filtered environment band");
    Expect(
        ReadPixel(sharp, 16, 16) == ReadPixel(blurred, 16, 16),
        "Background blur changed the reflected environment on a scene object");
    scene.background_blurriness_ = 2.0f;
    Expect(
        renderer.RenderToImage(view, {33, 33}).pixels_ == blurred.pixels_,
        "Background blur escaped the filtered atlas range");

    /*
     * A converged TAA view normally returns its cached pixels. Rotate the
     * probe and sky separately without resetting the view or moving the
     * camera. A stale frame would leave both samples unchanged.
     */
    scene.SetTaa(TaaOptions{.samples_per_frame_ = 32});
    scene.SetEnvironmentRotation({});
    scene.background_blurriness_ = 0;
    const auto settled = renderer.RenderToImage(view, {33, 33});
    scene.SetEnvironmentRotation({pi / 2, 0, 0});
    const auto relit = renderer.RenderToImage(view, {33, 33});
    Expect(ReadPixel(settled, 16, 16) != ReadPixel(relit, 16, 16) &&
               ReadPixel(settled, 0, 0) == ReadPixel(relit, 0, 0),
           "TAA reused stale reflected light or rotated the sky with the probe");
    scene.SetBackgroundRotation({0, pi, 0});
    const auto rotated = renderer.RenderToImage(view, {33, 33});
    Expect(ReadPixel(rotated, 16, 16) == ReadPixel(relit, 16, 16) &&
               ReadPixel(rotated, 0, 0) != ReadPixel(relit, 0, 0),
           "TAA reused a stale sky or rotated the probe with the sky");

    /*
     * With both axes at a quarter turn the inverse XYZ transform samples +Y on a
     * forward-facing mirror, while YXZ samples -X. Change only the order on the same
     * converged high-quality view to exercise both the lookup and history keys.
     */
    scene.SetHighQualityRendering();
    scene.SetEnvironmentRotation({pi / 2, pi / 2, 0});
    scene.background_rotation_         = scene.environment_rotation_;
    const auto xyz                     = renderer.RenderToImage(view, {33, 33});
    scene.environment_rotation_.order_ = EulerOrder::YXZ;
    const auto yxz                     = renderer.RenderToImage(view, {33, 33});
    Expect(
        ReadPixel(xyz, 16, 16)[1] > ReadPixel(yxz, 16, 16)[1] + 40 &&
            ReadPixel(xyz, 0, 0) == ReadPixel(yxz, 0, 0),
        "High-quality reflection ignored the Euler order or changed the sky");
    scene.background_rotation_.order_ = EulerOrder::YXZ;
    const auto skyYxz                 = renderer.RenderToImage(view, {33, 33});
    Expect(
        ReadPixel(skyYxz, 16, 16) == ReadPixel(yxz, 16, 16) &&
            ReadPixel(skyYxz, 0, 0) != ReadPixel(yxz, 0, 0),
        "High-quality sky order changed the lighting or reused the previous sky");
    scene.SetHighQualityRendering(false);
    scene.environment_intensity_ = scene.background_intensity_ = 0;
    const auto dark = renderer.RenderToImage(view, {33, 33});
    ExpectPixel(dark, 16, 16, {0, 0, 0, 255}, 1);
    ExpectPixel(dark, 0, 0, {0, 0, 0, 255}, 1);
}

/**
 * @brief Verify that the GPU samples unclipped high radiance at different roughness levels.
 * @param renderer Native device and retained View compositor.
 * @param options Backend configuration used for the timing without pixel transfers.
 * @param path Optional HDR or Ultra HDR panorama to load through the public API.
 * @param resolution Face resolution policy for the authored panorama.
 * @param background Whether to render the same radiance as a visible sky.
 * @return Lit sphere fixture displaying the loaded or synthesized environment.
 */
XOS::Nerion::Image VerifyHdrEnvironmentAtlas(
    XOS::Nerion::Isolated&               renderer,
    const XOS::Nerion::IsolatedOptions&  options,
    const std::filesystem::path&         path,
    XOS::Nerion::Environment::Resolution resolution,
    bool                                 background) {
    using namespace XOS::Nerion;
    constexpr PixelSize       kPanorama{32, 16};
    constexpr PixelSize       kFrame{512, 256};
    constexpr Color           kClear{0, 0, 0, 1};
    constexpr OutputTransform kOutput{.tone_mapping_ = ToneMapping::REINHARD, .srgb_ = true};
    std::array<float, 3 * kPanorama.width_ * kPanorama.height_> radiance{};
    // Use a continuous directional signal with a peak above the compact atlas's range.
    for (int y = 0; y < kPanorama.height_; ++y) {
        const auto sky = std::cos(std::numbers::pi_v<float> * (y + 0.5f) / kPanorama.height_);
        for (int x = 0; x < kPanorama.width_; ++x) {
            const auto phi      = 2 * std::numbers::pi_v<float> * (x + 0.5f) / kPanorama.width_;
            const auto first    = (y * kPanorama.width_ + x) * 3;
            radiance[first]     = 34 + 24 * std::cos(phi);
            radiance[first + 1] = 28 + 18 * sky;
            radiance[first + 2] = 17 + 12 * std::sin(phi);
        }
    }

    Scene      scene;
    const auto sphere = Geometry::Sphere(0.82f, 48, 24);
    const auto add    = [&](float x, float metalness, float roughness) {
        MeshStandardMaterial material;
        material.metalness_ = metalness;
        material.roughness_ = roughness;
        auto mesh           = scene.CreateChild<Mesh>(sphere, material);
        mesh->position_.x_  = x;
    };
    // The matte sphere samples the diffuse tail, while both metals use different specular bands.
    add(-1.9f, 1, 0.0f);
    add(0, 1, 0.66f);
    add(1.9f, 0, 1.0f);
    PerspectiveCamera camera{35};
    camera.position_.z_ = 5.7f;
    const SceneView view{scene, camera};
    renderer.SetClearColor(kClear);
    renderer.SetOutputTransform(kOutput);

    const auto render     = [&] { return renderer.RenderToImage(view, kFrame); };
    const auto checkScale = [&](auto build) {
        scene.environment_         = build(1.0f);
        const auto& atlas          = scene.environment_->Atlas();
        const auto [width, height] = atlas->GetImage().size_;
        Expect(
            atlas->IsRgba16f() && atlas->PixelBytes().size() == std::size_t(width) * height * 8,
            "Bright environments must upload a complete linear HDR atlas");
        scene.environment_intensity_ = 1.0f / 64;
        auto low                     = render();
        scene.environment_           = build(2.0f);
        scene.environment_intensity_ = 1.0f / 128;
        const auto high              = render();
        // Power-of-two scaling is exact in binary16 here. Allow one display code value for GPU
        // interpolation and tone-mapping roundoff, and require energy to reach all three objects.
        for (std::size_t i = 0; i < low.pixels_.size(); ++i) {
            Expect(
                std::abs(int(low.pixels_[i]) - int(high.pixels_[i])) <= 1,
                "Doubling HDR radiance and halving intensity changed the rendered energy");
        }
        for (const int x : {120, 256, 392}) {
            const auto pixel = ReadPixel(low, x, kFrame.height_ / 2);
            Expect(
                std::max({pixel[0], pixel[1], pixel[2]}) > 30,
                "HDR environment energy did not reach a fixture material");
        }
        return low;
    };
    checkScale([](float scale) {
        const std::array radiance{48 * scale, 20 * scale, 6 * scale};
        return Environment::FromEquirectangular({1, 1}, radiance);
    });
    auto result = checkScale([&](float scale) {
        auto samples = radiance;
        for (auto& sample : samples) {
            sample *= scale;
        }
        return Environment::FromEquirectangular(kPanorama, samples);
    });
    if (background) {
        // A bright, uniform sky covers the whole empty View, even without image-based lighting.
        Scene sky;
        const std::array skyRadiance{4.0f, 1.0f, 0.25f};
        sky.background_environment_ = Environment::FromEquirectangular({1, 1}, skyRadiance);
        sky.background_intensity_   = 0.5f;
        sky.background_             = Color{0, 0, 0, 0};
        // This plane would remove the cube if the sky entered geometry clipping.
        sky.SetClippingPlanes(std::array{ClippingPlane{{0, 1, 0}, -100}});
        const SceneView skyView{sky, camera};
        renderer.SetClearColor({0, 0, 0, 0});
        const auto visibleSky = renderer.RenderToImage(skyView, kFrame);
        for (const auto& [x, y] : {std::pair{0, 0}, {511, 0}, {256, 128}, {0, 255}, {511, 255}}) {
            ExpectPixel(visibleSky, x, y, {213, 156, 94, 255}, 1);
        }
        sky.background_environment_.reset();
        ExpectPixel(renderer.RenderToImage(skyView, kFrame), 0, 0, {0, 0, 0, 0}, 0);
        renderer.SetClearColor(kClear);
    }
    if (!path.empty()) {
        const auto start   = Detail::ReadbackProfile::Clock::now();
        scene.environment_ = Environment::LoadHdr(path, resolution);
        const auto  load   = Detail::ReadbackProfile::Elapsed(start);
        const auto& atlas  = scene.environment_->Atlas();
        Expect(atlas->IsRgba16f(), "The real HDR panorama lost its wide range");
        const auto size = atlas->GetImage().size_;
        Expect(
            resolution != Environment::Resolution::COMPACT || size.width_ <= 774,
            "Compact HDR import must limit cube faces to 256 texels");
        std::cout << "HDR environment atlas " << size.width_ << 'x' << size.height_ << ", "
                  << atlas->PixelBytes().size() << " bytes, decode and bake " << load << " ms\n";
        scene.environment_intensity_ = 1;
    }
    if (background) {
        // The reference scene reuses the same image for its reflective materials and sky.
        scene.background_environment_ = scene.environment_;
    }
    if (background || !path.empty()) {
        result = render();
    }
    if (background) {
        // The guided raster must keep the sky visible without treating it as a surface.
        scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
        const auto guided = render();
        ExpectPixel(guided, 16, 16, ReadPixel(result, 16, 16), 1);
        scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    }
    std::cout << "HDR environment energy preserved in uniform, sharp, rough and diffuse lighting"
              << (background ? " and the camera background\n" : "\n");

    // Keep output size and shader costs separate. All frames update the camera and both
    // resolutions are warmed before timing to exclude allocation and compilation.
    constexpr std::array kSizes{
        kFrame, PixelSize{1920, 960}
    };
    const auto         device = Detail::MakeDevice(options);
    Detail::Compositor compositor;
    if (background) {
        // Count allocations and commands before and after enabling the same uploaded atlas.
        auto sky = std::move(scene.background_environment_);
        const auto& baseline = compositor.Build(view, kFrame, 1, kClear, kOutput);
        const auto targets   = baseline.targets_.size();
        const auto passes    = baseline.passes_.size();
        const auto draws     = baseline.draws_.size();
        compositor.Finish(false);

        scene.background_environment_ = std::move(sky);
        const auto& withSky = compositor.Build(view, kFrame, 1, kClear, kOutput);
        Expect(withSky.targets_.size() == targets && withSky.passes_.size() == passes &&
                   withSky.draws_.size() == draws + 1,
               "The sky must use the existing scene raster and add only one draw");
        compositor.Finish(false);
    }
    using Profile = Detail::ReadbackProfile;
    for (const auto size : kSizes) {
        constexpr int               kWarmup = 20;
        constexpr int               kFrames = 100;
        constexpr int               kP95    = kFrames * 95 / 100 - 1;
        std::array<double, kFrames> elapsed{};
        for (int i = -kWarmup; i < static_cast<int>(elapsed.size()); ++i) {
            const auto start    = Profile::Clock::now();
            camera.position_.x_ = 0.22f * std::sin(0.093f * i);
            const auto& frame   = compositor.Build(view, size, 1, kClear, kOutput);
            device->RenderOffscreenAndWait(frame);
            compositor.Finish(true);
            if (i >= 0) {
                elapsed[i] = Profile::Elapsed(start);
            }
        }
        std::ranges::sort(elapsed);
        std::cout << "HDR environment update to GPU completion (" << size.width_ << 'x'
                  << size.height_ << "), p50 " << elapsed[kFrames / 2 - 1] << " ms, p95 "
                  << elapsed[kP95] << " ms\n";

        // Profile a second sequence. Report the stages of one actual tail frame instead of
        // adding independent stage percentiles that can come from different frames.
        std::array<std::pair<double, std::array<double, 5>>, kFrames> stages;
        for (int i = 0; i < kFrames; ++i) {
            const auto start    = Profile::Clock::now();
            camera.position_.x_ = 0.22f * std::sin(0.093f * i);
            const auto& frame   = compositor.Build(view, size, 1, kClear, kOutput);
            const auto  plan    = Profile::Elapsed(start);
            Detail::OffscreenCompletionProfile profile;
            device->RenderOffscreenAndWait(frame, &profile);
            compositor.Finish(true);
            stages[i] = {
                Profile::Elapsed(start),
                {plan,
                                  profile.prepare_ms_,
                                  profile.encode_ms_,
                                  profile.submit_ms_,
                                  profile.wait_ms_}
            };
        }
        std::ranges::sort(stages);
        const auto& [total, timings]                      = stages[kP95];
        const auto& [plan, prepare, encode, submit, wait] = timings;
        std::cout << "HDR completion stages at p95 (" << size.width_ << 'x' << size.height_
                  << "), total " << total << " ms, CPU plan " << plan << " ms, prepare " << prepare
                  << " ms, encode " << encode << " ms, submit " << submit << " ms, wait " << wait
                  << " ms\n";
    }

    // Measure retained View updates without downloading pixels. Drain the whole batch with a
    // compose-only frame so an implementation cannot report time spent merely queuing work.
    constexpr int         kQueuedViews = 30;
    constexpr PixelSize   kQueuedExtent{1920, 960};
    std::array<double, 7> queued{};
    const auto            update = [&](PixelSize size, int pose) {
        camera.position_.x_     = 0.22f * std::sin(0.093f * pose);
        const auto& updateFrame = compositor.BuildUpdate(view, size, 1, kClear, true);
        device->Update(updateFrame);
        compositor.Finish(true);
    };
    for (int run = -1; run < static_cast<int>(queued.size()); ++run) {
        const auto start = Profile::Clock::now();
        for (int pose = 0; pose < kQueuedViews; ++pose) {
            update(kQueuedExtent, pose);
        }
        const auto& compose = compositor.Build(view, kQueuedExtent, 1, kClear, kOutput, false);
        device->RenderOffscreenAndWait(compose);
        compositor.Finish(true);
        if (run >= 0) {
            queued[run] = Profile::Elapsed(start) / kQueuedViews;
        }
    }
    std::ranges::sort(queued);
    std::cout << "HDR queued View update plus completed composition (1920x960), batch p50 "
              << queued[queued.size() / 2] << " ms per update\n";

    // Cycle through more updates than the native queue can hold, ending at the captured pose.
    for (int pose : {5, 10, 15, 20, 0}) {
        update(kFrame, pose);
    }
    const auto& compose     = compositor.Build(view, kFrame, 1, kClear, kOutput, false);
    const auto  queuedImage = device->Readback(compose);
    compositor.Finish(true);
    Expect(
        queuedImage.pixels_ == result.pixels_,
        "Queued View updates changed the retained HDR frame");

    // Run diagnostic timestamps on a dedicated device after the uninstrumented frame benchmark.
    // The pixel copy is outside the GPU interval. A larger target exposes pixel-dependent costs.
    auto profiledOptions               = options;
    profiledOptions.enable_gpu_timing_ = true;
    const auto profiled                = Detail::MakeDevice(profiledOptions);
    for (const auto size : kSizes) {
        std::vector<double> plan;
        std::vector<double> encode;
        std::vector<double> gpu;
        std::vector<double> draw;
        std::vector<double> output;
        constexpr int       kProfileSamples = 21;
        for (int i = -5; i < kProfileSamples; ++i) {
            const auto started   = Profile::Clock::now();
            camera.position_.x_  = 0.22f * std::sin(0.093f * i);
            const auto& frame    = compositor.Build(view, size, 1, kClear, kOutput);
            const auto  prepared = Profile::Elapsed(started);
            Profile     profile{.measure_scene_output_ = true};
            static_cast<void>(profiled->Readback(frame, &profile));
            compositor.Finish(true);
            if (i < 0) {
                continue;
            }
            plan.push_back(prepared);
            encode.push_back(profile.encode_ms_);
            if (profile.gpu_render_ms_) {
                gpu.push_back(*profile.gpu_render_ms_);
            }
            if (profile.scene_draw_ms_) {
                draw.push_back(*profile.scene_draw_ms_);
            }
            if (profile.output_ms_) {
                output.push_back(*profile.output_ms_);
            }
        }
        const auto print = [](const char* label, std::vector<double>& samples) {
            if (!samples.empty()) {
                std::ranges::sort(samples);
                std::cout << ", " << label << ' ' << samples[samples.size() / 2] << " ms";
            }
        };
        std::cout << "HDR environment diagnostic p50 (" << size.width_ << 'x' << size.height_
                  << ')';
        print("CPU plan", plan);
        print("CPU encode", encode);
        print("GPU render", gpu);
        print("GPU draw", draw);
        print("GPU output", output);
        std::cout << '\n';
    }
    return result;
}

/**
 * @brief Sample the native depth surface through the retained composition path.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestSampleableDepth(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 1});
    Scene scene;
    scene.Add(std::make_shared<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    }));
    const PerspectiveCamera camera{45, 1, 9};
    ViewGroup               root;
    auto&                   view = root.Add(SceneView{scene, camera});
    view.SetBounds({4, 4, 32, 32});
    ExpectPixel(renderer.RenderToImage(root, {48, 48}), 20, 20, {255, 0, 0, 255});
    view.SetDepthVisualization(true);
    renderer.UpdateView(root, {48, 48});
    const auto depth = renderer.ComposeToImage(root, {48, 48});
    // The visible face of the unit box is 3.5 world units from the camera.
    ExpectPixel(depth, 20, 20, {80, 80, 80, 255});
    ExpectPixel(depth, 8, 8, {255, 255, 255, 255});
    ExpectPixel(depth, 2, 2, {0, 0, 0, 255});
    view.SetDepthVisualization(false);
    ExpectPixel(renderer.RenderToImage(root, {48, 48}), 20, 20, {255, 0, 0, 255});
    view.SetDepthVisualization(true);
    Expect(
        renderer.RenderToImage(root, {48, 48}).pixels_ == depth.pixels_,
        "Re-enabling sampled depth changed the retained View pixels");
}

/**
 * @brief Render a colored box and mirror with optional occlusion, IBL or tinted transmission.
 * @param renderer Renderer instance used by the test or capture.
 * @param roughness Material roughness used by the fixture.
 * @param strength Intensity of the effect under test.
 * @param block Whether to draw an unlit occluder in the reflection path.
 * @param environment Whether to light the mirror from the studio environment.
 * @param glassPane Whether to place a tinted pane between the scene and the camera.
 * @return The test frame read back from the renderer.
 */
XOS::Nerion::Image RenderScreenReflections(
    XOS::Nerion::Isolated& renderer,
    float          roughness,
    float          strength,
    bool           block       = false,
    bool           environment = false,
    bool           glassPane   = false) {
    using namespace XOS::Nerion;
    renderer.SetClearColor({0.025f, 0.033f, 0.05f, 1});
    renderer.SetOutputTransform({.linear_hdr_ = true});
    Scene                scene;
    const auto           box = Geometry::Box();
    MeshStandardMaterial mirror;
    mirror.color_       = {0.75f, 0.75f, 0.75f, 1};
    mirror.metalness_   = 1;
    mirror.roughness_   = roughness;
    auto floor          = std::make_shared<Mesh>(box, mirror);
    floor->position_.y_ = -0.07f;
    floor->scale_.Set(12, 0.1f, 12);
    scene.Add(floor);
    auto object = std::make_shared<Mesh>(
        box,
        MeshBasicMaterial{
            {0.9f, 0.09f, 0.025f, 1}
    });
    object->position_.y_ = 0.8f;
    object->scale_.Set(1.35f, 1.6f, 0.9f);
    scene.Add(object);
    if (block) {
        auto occluder = std::make_shared<Mesh>(
            box,
            MeshBasicMaterial{
                {0.07f, 0.25f, 0.7f, 1}
        });
        occluder->position_.Set(0, 0.18f, 1.45f);
        occluder->scale_.Set(0.78f, 0.35f, 0.31f);
        scene.Add(occluder);
    }
    if (environment) {
        scene.environment_ = Environment::Studio();
    }
    if (glassPane) {
        MeshStandardMaterial glass;
        glass.ior_                  = 1;
        glass.transmission_         = 1;
        glass.roughness_            = 0;
        glass.specular_intensity_   = 0;
        glass.thickness_            = 1;
        glass.attenuation_distance_ = 1;
        glass.attenuation_color_    = {0.65f, 0.78f, 1, 1};
        // Bake the pane dimensions into its mesh so IOR 1 keeps volume rays straight.
        auto pane = std::make_shared<Mesh>(Geometry::Box(8, 6, 0.02f), glass);
        pane->position_.Set(0, 1.5f, 3.25f);
        scene.Add(pane);
    }
    PerspectiveCamera camera{44, 0.1f, 35};
    camera.position_.Set(0, 2.8f, 5.4f);
    camera.LookAt(0, 0.24f, 0);
    SceneView view{scene, camera};
    if (strength > 0) {
        view.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{.strength_ = strength});
    }
    return renderer.RenderToImage(view, {240, 160});
}

/**
 * @brief Verify reflection hits, receiver precision, roughness, depth and glass ordering.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestScreenReflections(XOS::Nerion::Isolated& renderer) {
    if (!renderer.SupportsScreenSpaceReflections()) {
        return;
    }
    const auto baseline = RenderScreenReflections(renderer, 0.05f, 0);
    const auto polished = RenderScreenReflections(renderer, 0.05f, 1);
    const auto rough    = RenderScreenReflections(renderer, 0.82f, 1);
    const auto blocked  = RenderScreenReflections(renderer, 0.05f, 1, true);
    // The box remains red at its original location, and the lower image is its mirrored copy.
    ExpectPixel(polished, 120, 62, {230, 23, 6, 255});
    std::size_t hits = 0;
    for (int y = 99; y < 130; ++y) {
        for (int x = 96; x < 144; ++x) {
            if (ReadPixel(polished, x, y)[0] > ReadPixel(baseline, x, y)[0] + 45) {
                ++hits;
            }
        }
    }
    Expect(hits > 170, "Opaque screen reflection missed the mirrored box");
    Expect(
        rough.pixels_ == baseline.pixels_, "Very rough metal retained a sharp screen reflection");
    ExpectPixel(polished, 194, 112, {0, 0, 0, 255});
    ExpectPixel(blocked, 120, 100, {18, 64, 179, 255});

    // A ray that leaves the View must retain the material's studio reflection.
    const auto iblOnly = RenderScreenReflections(renderer, 0.05f, 0, false, true);
    const auto iblSsr  = RenderScreenReflections(renderer, 0.05f, 1, false, true);
    const auto missed  = ReadPixel(iblOnly, 194, 112);
    Expect(
        missed[0] + missed[1] + missed[2] > 10 && ReadPixel(iblSsr, 194, 112) == missed,
        "A missed screen reflection changed the environment contribution");

    // The transmitted reflection must pick up the pane's tint from the final color capture.
    const auto  paneOnly   = RenderScreenReflections(renderer, 0.05f, 0, false, false, true);
    const auto  paneSsr    = RenderScreenReflections(renderer, 0.05f, 1, false, false, true);
    std::size_t tintedHits = 0;
    for (int y = 99; y < 130; ++y) {
        for (int x = 96; x < 144; ++x) {
            const int direct = ReadPixel(polished, x, y)[0];
            const int tinted = ReadPixel(paneSsr, x, y)[0];
            tintedHits += tinted > ReadPixel(paneOnly, x, y)[0] + 25 && tinted + 5 < direct;
        }
    }
    Expect(tintedHits > 120, "Glass did not sample the tinted screen reflection");

    /*
     * The nearly coplanar first depth sample on this floor must not stop the
     * reflected ray before it reaches the blue panel farther down the screen.
     */
    using namespace XOS::Nerion;
    Scene      grazing;
    const auto camera = sample::ConfigureIndirectLight(grazing);
    grazing.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{});
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const auto reflected =
        ReadPixel(renderer.RenderToImage(SceneView{grazing, camera}, {960, 640}), 612, 464);
    renderer.SetOutputTransform({});
    Expect(
        reflected[2] > reflected[0] + 40 && reflected[3] == 255,
        "An unresolved initial depth crossing hid the blue panel's reflection");
}

/**
 * @brief Create the room and separated contacts shared by the two occlusion comparisons.
 * @param scene Empty scene receiving the fixed geometry and linear colors.
 * @return The floor mesh, suitable as a selective reflection receiver.
 */
std::shared_ptr<XOS::Nerion::Mesh> PopulateOcclusionFixture(XOS::Nerion::Scene& scene) {
    using namespace XOS::Nerion;
    const auto add = [&](Vec3 dimensions, Vec3 position, Color tint) {
        auto mesh = std::make_shared<Mesh>(
            Geometry::Box(dimensions.x_, dimensions.y_, dimensions.z_), MeshBasicMaterial{tint});
        mesh->position_ = position;
        scene.Add(mesh);
        return mesh;
    };
    auto floor = add({6, 0.4f, 5.8f}, {0, -0.2f, 0}, {0.5f, 0.53f, 0.61f, 1});
    add({6, 3, 0.25f}, {0, 1.25f, -2}, {0.43f, 0.48f, 0.56f, 1});
    add({1, 0.8f, 1.2f}, {-0.9f, 0.4f, 0.1f}, {0.65f, 0.32f, 0.17f, 1});
    add({1.2f, 1.25f, 0.8f}, {0.7f, 0.625f, -0.5f}, {0.2f, 0.48f, 0.61f, 1});
    return floor;
}

/**
 * @brief Capture SSAO and its diagnostics for the stock perspective and orthographic fixtures.
 * @param renderer Native backend being compared.
 * @return Two groups of five images in projection and output order.
 */
XOS::Nerion::Image CaptureSsao(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{96, 64};
    Scene scene;
    PopulateOcclusionFixture(scene);
    PerspectiveCamera perspective{42, 0.2f, 14};
    OrthographicCamera ortho{-3.9f, 3.9f, 2.6f, -2.6f, 0.2f, 14};
    const std::array<Camera*, 2> cameras{&perspective, &ortho};
    using Output = SsaoOptions::Output;
    constexpr std::array modes{Output::COMPOSITE, Output::RAW, Output::BLUR,
                               Output::DEPTH, Output::NORMAL};
    Image atlas{{size.width_, size.height_ * int(cameras.size() * modes.size())}, {}};
    renderer.SetClearColor({0.11f, 0.15f, 0.19f, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    for (auto* camera : cameras) {
        camera->position_.Set(3.6f, 2.8f, 5.5f);
        camera->LookAt(0, 0.3f, 0);
        SceneView view{scene, *camera};
        SsaoOptions options{.kernel_radius_ = 1.1f, .min_distance_ = 0.004f,
                            .max_distance_ = 0.12f};
        view.SetPostEffects({PostEffect::Ssao(options)});
        const auto composite = renderer.RenderToImage(view, size);
        view.SetPostEffects({});
        const auto beauty = renderer.ComposeToImage(view, size);
        // An AO implementation that returns only the unfiltered image must fail the fixture.
        std::size_t darkened = 0;
        for (std::size_t index = 0; index < beauty.pixels_.size(); index += 4) {
            darkened += int(composite.pixels_[index]) + 5 < beauty.pixels_[index];
            Expect(composite.pixels_[index + 3] == beauty.pixels_[index + 3],
                   "SSAO changed the view's alpha coverage");
        }
        Expect(darkened > 100, "SSAO did not darken any contacts in the fixture");
        for (auto mode : modes) {
            options.output_ = mode;
            view.SetPostEffects({PostEffect::Ssao(options)});
            const auto image = renderer.ComposeToImage(view, size);
            atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
        }
        // Test target resizing, transparent coverage and a guide rendered with an alternate count.
        constexpr PixelSize odd{97, 65};
        renderer.SetTransparentBackground(true);
        view.SetPostEffects({});
        const auto transparentBeauty = renderer.RenderToImage(view, odd);
        options.output_ = Output::COMPOSITE;
        options.kernel_size_ = 16;
        view.SetPostEffects({PostEffect::Ssao(options)});
        const auto transparentSsao = renderer.RenderToImage(view, odd);
        for (std::size_t index = 3; index < transparentBeauty.pixels_.size(); index += 4) {
            Expect(transparentSsao.pixels_[index] == transparentBeauty.pixels_[index],
                   "SSAO changed transparent coverage after resizing");
        }
        renderer.SetTransparentBackground(false);
    }
    return atlas;
}

/**
 * @brief Validate custom shaders against retained images, native resources and an ordered stack.
 * @param renderer Device that will compile and execute the authored program.
 * @return Linear RGB comparison rows for the Three.js r187 ShaderPass fixture.
 */
XOS::Nerion::Image CaptureShaderPass(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    using namespace XOS::Nerion::Benchmark;
    constexpr PixelSize size{96, 64};
    const ShaderSources fragment{
        kShaderFixtureFragment,
        kShaderFixtureMetalFragment,
        {std::begin(kShaderFixtureFragmentSpirv), std::end(kShaderFixtureFragmentSpirv)},
        kShaderFixtureD3d12Fragment
    };
    const ShaderSources vertex{
        kShaderFixtureVertex,
        kShaderFixtureMetalVertex,
        {std::begin(kShaderFixtureVertexSpirv), std::end(kShaderFixtureVertexSpirv)},
        kShaderFixtureD3d12Vertex
    };
    const auto                standard = std::make_shared<const FullscreenShader>(fragment);
    const auto                authored = std::make_shared<const FullscreenShader>(fragment, vertex);
    constexpr TextureSampling nearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    const auto texture = [&](unsigned channel, const std::array<std::uint8_t, 4>& values) {
        Image pixels{
            {2, 2},
            std::vector<std::uint8_t>(16)
        };
        for (unsigned index = 0; index < values.size(); ++index) {
            pixels.pixels_[index * 4 + channel] = values[index];
            pixels.pixels_[index * 4 + 3]       = 255;
        }
        return std::make_shared<const Texture>(pixels, TextureColorSpace::LINEAR, nearest);
    };
    ShaderOptions options{
        .program_  = standard,
        .textures_ = {
                      texture(0, {16, 64, 128, 224}),
                      texture(1, {208, 144, 80, 32}),
                      texture(2, {96, 240, 32, 176})}
    };
    Canvas2D canvas;
    canvas.FillRect({7, 5, 40, 20}, {0.16f, 0.48f, 0.8f, 1});
    canvas.FillRect({30, 26, 62, 29}, {0.72f, 0.24f, 0.08f, 0.5f});
    canvas.FillRect({5, 49, 19, 11}, {0.125f, 0.25f, 0.45f, 0.75f});
    CanvasView view{canvas};
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 0});
    renderer.SetTransparentBackground(true);
    renderer.SetPostEffects({});
    const auto baseline    = renderer.RenderToImage(view, size);
    options.uniforms_[0]   = {0.75f, 0.25f, 1, 0};
    const auto firstEffect = PostEffect::Shader(options);
    view.SetPostEffects({firstEffect});
    const auto tinted    = renderer.ComposeToImage(view, size);
    options.uniforms_[0] = {0.5f, 0.38f, -2, 0};
    view.SetPostEffects({PostEffect::Shader(options)});
    const auto changed = renderer.ComposeToImage(view, size);
    Expect(
        tinted.pixels_ != baseline.pixels_ && changed.pixels_ != tinted.pixels_,
        "Custom shader inputs or uniforms did not change the retained image");
    Expect(
        ReadPixel(tinted, 40, 35)[3] == ReadPixel(baseline, 40, 35)[3],
        "Custom shader failed to preserve fractional canvas coverage");

    options.program_     = authored;
    options.uniforms_[0] = {0.6f, 0.3f, 0, 0};
    options.uniforms_[1] = {1, 0, 0, 0};
    view.SetPostEffects({PostEffect::Shader(options)});
    const auto uncropped    = renderer.ComposeToImage(view, size);
    options.uniforms_[0][3] = 1;
    const auto vertexEffect = PostEffect::Shader(options);
    view.SetPostEffects({vertexEffect});
    const auto cropped = renderer.ComposeToImage(view, size);
    Expect(
        ReadPixel(uncropped, 7, 35)[3] > 120 && ReadPixel(cropped, 7, 35) == Pixel{0, 0, 0, 0},
        "Vertex UVs or cleared coverage around discarded fragments were wrong");

    view.SetPostEffects({firstEffect, vertexEffect});
    const auto chain = renderer.ComposeToImage(view, size);
    Expect(chain.pixels_ != cropped.pixels_, "Custom stages did not read the preceding color");
    view.SetPostEffects({firstEffect});
    renderer.SetPostEffects({vertexEffect});
    const auto finalStack = renderer.ComposeToImage(view, size);
    Expect(finalStack.pixels_ == chain.pixels_, "Custom frame and View stacks disagreed");
    renderer.SetPostEffects({});

    /*
     * At an opaque pixel the fixture can pass through the primary RGB using only its
     * three auxiliary inputs. This checks fallback after the same program used real textures.
     */
    ShaderOptions fallback{.program_ = standard};
    fallback.uniforms_[0] = {0, 1, 0, 0};
    view.SetPostEffects({PostEffect::Shader(fallback)});
    const auto defaultTextures = renderer.ComposeToImage(view, size);
    Expect(ReadPixel(defaultTextures, 16, 15) == ReadPixel(baseline, 16, 15),
           "A missing auxiliary texture did not sample the primary image");

    Scene maskScene;
    auto  leftHalf         = std::make_shared<Mesh>(Geometry::Plane(1, 2), MeshBasicMaterial{});
    leftHalf->position_.x_ = -0.5f;
    maskScene.Add(leftHalf);
    OrthographicCamera maskCamera{-1, 1, 1, -1, 0.1f, 8};
    maskCamera.position_.z_ = 3;
    maskCamera.LookAt(0, 0, 0);
    view.SetPostEffects(
        {PostEffect::Mask(maskScene, maskCamera), firstEffect, PostEffect::CLEAR_MASK});
    const auto masked = renderer.ComposeToImage(view, size);
    Expect(
        ReadPixel(masked, 16, 15) == ReadPixel(tinted, 16, 15) &&
            ReadPixel(masked, 70, 35) == ReadPixel(baseline, 70, 35),
        "A masked custom shader altered pixels outside its coverage");

    Canvas2D hdrCanvas;
    hdrCanvas.FillRect({0, 0, 4, 4}, {2, 0.25f, 0.1f, 1});
    const CanvasView hdrView{hdrCanvas};
    options.program_     = standard;
    options.uniforms_[0] = {0.25f, 0, 0, 0};
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.SetPostEffects({PostEffect::Shader(options), PostEffect::OUTPUT});
    const auto highlight = ReadPixel(renderer.RenderToImage(hdrView, {4, 4}), 2, 2);
    Expect(
        highlight[2] >= 127 && highlight[2] <= 128 && highlight[3] == 255,
        "A custom shader clamped HDR before evaluating its uniforms");
    renderer.SetOutputTransform({});

    // Long shader chains can ping-pong between the same two targets without feedback.
    Detail::Compositor planner;
    const auto         repeated = std::vector<PostEffect>(10, firstEffect);
    view.SetPostEffects(repeated);
    const auto& plan   = planner.Build(view, size, 1, {});
    const auto  stages = std::ranges::count_if(plan.passes_, [](const auto& operation) {
        const auto* pass = std::get_if<Detail::ShaderPass>(&operation);
        if (pass) {
            Expect(pass->source_ != pass->target_, "Custom shader sampled its destination");
        }
        return pass != nullptr;
    });
    Expect(
        stages == 10 && plan.post_process_scratch_.size() == 2,
        "Custom shader stack allocated more than two transient targets");
    planner.Finish(false);

    options.uniforms_[0][0] = std::numeric_limits<float>::infinity();
    bool rejected           = false;
    try {
        static_cast<void>(PostEffect::Shader(options));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected, "Custom shader accepted nonfinite uniforms");
    renderer.SetPostEffects({});
    Image atlas{
        {size.width_, size.height_ * 5},
        {}
    };
    for (const auto* image : {&baseline, &tinted, &changed, &cropped, &chain}) {
        atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    return atlas;
}

/**
 * @brief Capture spiral SAO with and without depth-guided blur for both camera types.
 * @param renderer Native renderer used for the comparison.
 * @return Two groups of composite, raw, blurred and normal-view images.
 */
XOS::Nerion::Image CaptureSao(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{96, 64};
    Scene scene;
    PopulateOcclusionFixture(scene);
    PerspectiveCamera perspective{42, 0.2f, 14};
    OrthographicCamera ortho{-3.9f, 3.9f, 2.6f, -2.6f, 0.2f, 14};
    const std::array<Camera*, 2> cameras{&perspective, &ortho};
    using Output = SaoOptions::Output;
    Image atlas{{size.width_, 8 * size.height_}, {}};
    renderer.SetClearColor({0.11f, 0.15f, 0.19f, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    for (auto* camera : cameras) {
        camera->position_.Set(3.6f, 2.8f, 5.5f);
        camera->LookAt(0, 0.3f, 0);
        SceneView view{scene, *camera};
        SaoOptions options{.bias_ = 0.35f, .intensity_ = 0.16f, .scale_ = 2.4f,
                           .kernel_radius_ = 28, .min_resolution_ = 0.0025f,
                           .blur_radius_ = 5, .blur_standard_deviation_ = 2.7f,
                           .blur_depth_cutoff_ = 0.02f};
        view.SetPostEffects({PostEffect::Sao(options)});
        const auto composite = renderer.RenderToImage(view, size);
        options.output_ = Output::OCCLUSION;
        options.blur_ = false;
        view.SetPostEffects({PostEffect::Sao(options)});
        const auto raw = renderer.ComposeToImage(view, size);
        options.blur_ = true;
        view.SetPostEffects({PostEffect::Sao(options)});
        const auto blurred = renderer.ComposeToImage(view, size);
        options.output_ = Output::NORMAL;
        view.SetPostEffects({PostEffect::Sao(options)});
        const auto normals = renderer.ComposeToImage(view, size);
        ExpectPixel(raw, 0, 0, {255, 255, 255, 255}, 0);
        ExpectPixel(blurred, 0, 0, {255, 255, 255, 255}, 0);
        Expect(raw.pixels_ != blurred.pixels_, "SAO blur did not filter the spiral samples");
        for (const auto* image : {&composite, &raw, &blurred, &normals}) {
            atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
        }

        // Both ordered effects use one normal/depth guide, even when their gather passes differ.
        options.output_ = Output::COMPOSITE;
        view.SetPostEffects({PostEffect::Ssao(), PostEffect::Sao(options)});
        Detail::Compositor planner;
        const auto& frame = planner.Build(view, size, 1, {});
        const auto guides = std::ranges::count_if(frame.passes_, [&](const auto& pass) {
            const auto* draw = std::get_if<Detail::DrawPass>(&pass);
            return draw && frame.targets_[draw->target_].sample_depth_;
        });
        Expect(guides == 1, "SSAO and SAO created duplicate mesh guides");
        planner.Finish(true);

        renderer.SetTransparentBackground(true);
        view.SetPostEffects({});
        const auto transparentBeauty = renderer.RenderToImage(view, size);
        view.SetPostEffects({PostEffect::Sao({.intensity_ = 0})});
        const auto disabled = renderer.RenderToImage(view, size);
        const auto& disabledFrame = planner.Build(view, size, 1, {});
        Expect(disabled.pixels_ == transparentBeauty.pixels_ &&
               std::ranges::none_of(disabledFrame.targets_, &Detail::FrameTarget::sample_depth_),
               "A zero-strength SAO composite changed color or retained depth");
        planner.Finish(true);

        view.SetPostEffects({PostEffect::Sao(options)});
        const auto transparentSao = renderer.RenderToImage(view, size);
        for (std::size_t index = 3; index < transparentBeauty.pixels_.size(); index += 4) {
            Expect(transparentSao.pixels_[index] == transparentBeauty.pixels_[index],
                   "SAO changed the View's transparent coverage");
        }
        renderer.SetTransparentBackground(false);
    }
    return atlas;
}

/**
 * @brief Capture GTAO and its diagnostics with view-derived and screen-sized search radii.
 * @param renderer Native renderer used for the match against Three.js.
 * @return Perspective and orthographic composite, raw, denoised, depth, normal, and clipped AO captures.
 */
XOS::Nerion::Image CaptureGtao(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    using Output = GtaoOptions::Output;
    constexpr PixelSize size{96, 64};
    constexpr std::array modes{
        Output::COMPOSITE, Output::OCCLUSION, Output::DENOISE, Output::DEPTH, Output::NORMAL};
    Scene scene;
    PopulateOcclusionFixture(scene);
    PerspectiveCamera perspective{42, 0.2f, 14};
    OrthographicCamera ortho{-3.9f, 3.9f, 2.6f, -2.6f, 0.2f, 14};
    const std::array<Camera*, 2> cameras{&perspective, &ortho};
    Image atlas{{size.width_, static_cast<int>(cameras.size() * (modes.size() + 1)) * size.height_}, {}};
    renderer.SetClearColor({0.11f, 0.15f, 0.19f, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    for (auto* camera : cameras) {
        camera->position_.Set(3.6f, 2.8f, 5.5f);
        camera->LookAt(0, 0.3f, 0);
        SceneView view{scene, *camera};
        const bool screen = camera->IsOrthographic();
        GtaoOptions options{
            .radius_ = screen ? 0.2f : 0.85f, .distance_exponent_ = 0.9f, .thickness_ = 0.80f,
            .distance_falloff_ = 0.65f, .scale_ = 1.3f, .samples_ = screen ? 32u : 18u,
            .screen_space_radius_ = screen, .blend_intensity_ = 0.70f, .denoise_luma_phi_ = 2,
            .denoise_depth_phi_ = 0.5f, .denoise_normal_phi_ = 6, .denoise_radius_ = 5,
            .denoise_rings_ = 2.25f, .denoise_radius_exponent_ = 1.6f, .denoise_samples_ = 15};
        // Record centered geometry once, then exercise all diagnostics using the retained image.
        view.SetPostEffects({PostEffect::Gtao(options)});
        const auto composite = renderer.RenderToImage(view, size);
        atlas.pixels_.insert(atlas.pixels_.end(), composite.pixels_.begin(), composite.pixels_.end());
        std::vector<std::uint8_t> raw;
        for (const auto mode : std::span{modes}.subspan(1)) {
            options.output_ = mode;
            view.SetPostEffects({PostEffect::Gtao(options)});
            const auto image = renderer.ComposeToImage(view, size);
            if (mode == Output::OCCLUSION) {
                ExpectPixel(image, 0, 0, {255, 255, 255, 255}, 0);
                raw = image.pixels_;
            } else if (mode == Output::DENOISE) {
                ExpectPixel(image, 0, 0, {255, 255, 255, 255}, 0);
                Expect(image.pixels_ != raw, "GTAO did not filter visibility");
            }
            atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
        }
        options.clip_box_ = SceneBounds{{-1.6f, -0.5f, -1.0f}, {-0.30f, 1.6f, 1.2f}};
        options.output_ = Output::OCCLUSION;
        view.SetPostEffects({PostEffect::Gtao(options)});
        const auto clipped = renderer.ComposeToImage(view, size);
        Expect(clipped.pixels_ != raw, "GTAO clip box did not constrain visibility");
        const auto position = camera->position_;
        camera->position_.x_ += 1;
        // A compose-only frame must use the pose that produced its retained normal and depth.
        Expect(renderer.ComposeToImage(view, size).pixels_ == clipped.pixels_,
               "GTAO clip box sampled a newer pose than the retained geometry");
        camera->position_ = position;
        atlas.pixels_.insert(atlas.pixels_.end(), clipped.pixels_.begin(), clipped.pixels_.end());
        options.clip_box_.reset();

        renderer.SetTransparentBackground(true);
        view.SetPostEffects({});
        const auto beauty = renderer.RenderToImage(view, size);
        options.output_ = Output::COMPOSITE;
        view.SetPostEffects({PostEffect::Gtao(options)});
        const auto transparent = renderer.RenderToImage(view, size);
        for (std::size_t i = 3; i < beauty.pixels_.size(); i += 4) {
            Expect(beauty.pixels_[i] == transparent.pixels_[i], "GTAO changed scene coverage");
        }
        options.blend_intensity_ = 0;
        view.SetPostEffects({PostEffect::Gtao(options)});
        Expect(renderer.RenderToImage(view, size).pixels_ == beauty.pixels_, "Disabled GTAO changed color");
        Detail::Compositor planner;
        const auto& frame = planner.Build(view, size, 1, {});
        Expect(std::ranges::none_of(frame.targets_, &Detail::FrameTarget::sample_depth_),
               "Disabled GTAO retained an unused depth texture");
        planner.Finish(true);
        renderer.SetTransparentBackground(false);
    }
    return atlas;
}

/**
 * @brief Capture stack SSR and diagnostics at full and half resolution for both projections.
 * @param renderer Native backend compared with the WebGL reference.
 * @return Atlas of reflection outputs and diagnostics, including the receiver selection.
 */
XOS::Nerion::Image CaptureSsr(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    using Output = SsrOptions::Output;
    constexpr PixelSize size{96, 64};
    constexpr std::array results{Output::BEAUTY, Output::COMPOSITE, Output::REFLECTION,
        Output::REFLECTION, Output::DEPTH, Output::NORMAL, Output::COMPOSITE, Output::COMPOSITE,
        Output::COMPOSITE, Output::SELECTION};
    Scene scene;
    const auto floor = PopulateOcclusionFixture(scene);
    scene.background_ = Color{0, 0, 0, 1};
    PerspectiveCamera perspective{42, 0.2f, 14};
    OrthographicCamera ortho{-3.9f, 3.9f, 2.6f, -2.6f, 0.2f, 14};
    const std::array<Camera*, 2> cameras{&perspective, &ortho};
    Image atlas{{size.width_, static_cast<int>(2 * (results.size() + 2)) * size.height_}, {}};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    for (auto* camera : cameras) {
        camera->position_.Set(3.6f, 2.8f, 5.5f);
        camera->LookAt(0, 0.3f, 0);
        SceneView view{scene, *camera};
        const SsrOptions standard{.opacity_ = 0.9f, .max_distance_ = 3.2f, .thickness_ = 0.035f};
        // Build the geometry and color once to exercise compose-only parameter changes.
        auto selective = standard;
        selective.selected_ = std::vector<std::weak_ptr<const Object3D>>{floor};
        view.SetPostEffects({PostEffect::Ssr(selective)});
        static_cast<void>(renderer.RenderToImage(view, size));
        std::vector<std::uint8_t> beauty, composite, raw;
        for (std::size_t index = 0; index < results.size(); ++index) {
            auto options = index >= 8 ? selective : standard;
            options.output_ = results[index];
            options.blur_ = index != 2;
            if (index == 6) {
                options.resolution_scale_ = 0.5f;
            } else if (index == 7) {
                options.infinite_thickness_ = true;
                options.distance_attenuation_ = false;
                options.fresnel_ = false;
            }
            view.SetPostEffects({PostEffect::Ssr(options)});
            const auto image = renderer.ComposeToImage(view, size);
            if (index == 0) {
                beauty = image.pixels_;
            } else if (index == 1) {
                composite = image.pixels_;
                Expect(composite != beauty, "SSR rays failed to reflect the test meshes");
            } else if (index == 2) {
                raw = image.pixels_;
                ExpectPixel(image, 0, 0, {0, 0, 0, 0}, 0);
            } else if (index == 3) {
                Expect(raw != image.pixels_, "SSR blur did not filter the reflection layer");
            } else if (index >= 6 && index <= 8) {
                Expect(composite != image.pixels_, "SSR settings did not change the reflection");
            } else if (index == 9) {
                for (std::size_t i = 0; i < beauty.size(); i += 4) {
                    if (beauty[i] == 128 && beauty[i + 1] == 135 && beauty[i + 2] == 156) {
                        Expect(image.pixels_[i] == 255, "SSR selection omitted visible floor triangles");
                    } else {
                        Expect(image.pixels_[i] == 0, "SSR selection included an unselected mesh");
                    }
                }
            }
            atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
        }
        auto bounce = standard;
        bounce.bouncing_ = true;
        view.SetPostEffects({PostEffect::Ssr(bounce)});
        const auto firstBounce = renderer.ComposeToImage(view, size);
        Expect(firstBounce.pixels_ == composite, "An empty SSR history did not seed from current color");

        // Export prepares a preview but must not commit another iteration of the history.
        const auto preview = std::filesystem::temp_directory_path() /
            ("nxr-ssr-preview-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".png");
        renderer.SavePng(view, preview);
        std::filesystem::remove(preview);
        const auto secondBounce = renderer.ComposeToImage(view, size);
        Expect(secondBounce.pixels_ != firstBounce.pixels_, "SSR did not read the previous composite");
        for (const auto* image : {&firstBounce, &secondBounce}) {
            atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
        }
        view.SetPostEffects({PostEffect::Ssr({.opacity_ = 0})});
        Expect(renderer.RenderToImage(view, size).pixels_ == beauty, "Disabled SSR changed color");
        Detail::Compositor planner;
        const auto& frame = planner.Build(view, size, 1, {});
        Expect(std::ranges::none_of(frame.targets_, &Detail::FrameTarget::sample_depth_),
               "Disabled SSR allocated a mesh guide");
        planner.Finish(true);

        // A tone-mapped stack must keep bright reflected radiance in both temporary targets.
        view.SetPostEffects({PostEffect::Ssr(standard)});
        const auto& hdrFrame = planner.Build(view, size, 1, {}, {ToneMapping::ACES_FILMIC, 1, true});
        for (const auto& operation : hdrFrame.passes_) {
            if (const auto* geometry = std::get_if<Detail::OcclusionPass>(&operation);
                geometry && geometry->controls_[7] == 7) {
                Expect(hdrFrame.targets_[geometry->target_].hdr_, "SSR clipped HDR reflection radiance");
            }
        }
        planner.Finish(true);
    }
    renderer.SetTransparentBackground(false);
    return atlas;
}

/**
 * @brief Capture off-camera radiance and oblique clipping in a depth-tested planar mirror.
 * @param renderer Native backend for comparison with the Three.js Reflector addon.
 * @return Four stacked captures sharing the same authored objects and linear colors.
 */
XOS::Nerion::Image CapturePlanarReflection(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{128, 96};
    Image atlas{{size.width_, 4 * size.height_}, {}};
    Scene scene;
    scene.background_ = Color{0.06f, 0.075f, 0.10f, 1};
    const auto add = [&](Vec3 scale, Vec3 position, Color tint) {
        auto mesh = std::make_shared<Mesh>(
            Geometry::Box(scale.x_, scale.y_, scale.z_), MeshBasicMaterial{tint});
        mesh->position_ = position;
        scene.Add(mesh);
        return mesh;
    };
    add({0.8f, 0.62f, 0.68f}, {0.78f, 0.88f, 1.25f}, {0.85f, 0.34f, 0.08f, 1});
    add({0.78f, 0.62f, 0.68f}, {-0.63f, 1.75f, 5.65f}, {0.95f, 0.10f, 0.82f, 1});
    // Force the rejected object through CPU frustum culling to exercise actual GPU clipping.
    add({0.96f, 0.83f, 0.42f}, {0.05f, 1.3f, -0.58f}, {0.08f, 0.84f, 0.09f, 1})
        ->frustum_culled_ = false;
    add({6, 0.18f, 7}, {0, -0.19f, 1}, {0.27f, 0.33f, 0.39f, 1});
    ReflectorOptions options{.color_ = {0.5f, 0.5f, 0.5f, 1}, .samples_ = 1};
    auto mirror = std::make_shared<Reflector>(Geometry::Plane(3.25f, 2.27f), options);
    mirror->position_.Set(0, 1.35f, 0);
    PerspectiveCamera perspective{43, 0.15f, 16};
    perspective.position_.Set(0, 1.4f, 4.4f);
    perspective.LookAt(0, 1.3f, 0);
    OrthographicCamera ortho{-2.25f, 2.25f, 1.6875f, -1.6875f, 0.15f, 16};
    ortho.position_.Set(0.62f, 1.7f, 4.4f);
    ortho.LookAt(0, 1.3f, 0);
    SceneView front{scene, perspective};
    SceneView side{scene, ortho};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const auto original = renderer.RenderToImage(front, size);
    scene.Add(mirror);
    const auto full = renderer.RenderToImage(front, size);
    const auto count = [](const Image& image, auto predicate) {
        std::size_t matching = 0;
        for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
            matching += predicate(image.pixels_[i], image.pixels_[i + 1], image.pixels_[i + 2]);
        }
        return matching;
    };
    const auto magenta = [](int r, int g, int b) { return r > 170 && b > 135 && g < 65; };
    const auto green = [](int r, int g, int b) { return g > 160 && r < 40 && b < 50; };
    Expect(count(original, magenta) == 0 && count(full, magenta) > 30,
           "Planar mirror did not show the object behind the viewing camera");
    Expect(count(original, green) > 30 && count(full, green) == 0,
           "Planar capture reflected geometry behind the mirror plane");
    Expect(renderer.ComposeToImage(front, size).pixels_ == full.pixels_,
           "Compose-only changed the retained mirror capture");

    // The off-camera magenta box lies beyond this world plane. The plane must be projected
    // for the reflected camera as well as for the main View.
    scene.SetClippingPlanes(std::array{ClippingPlane{{0, 0, -1}, 4.4f}});
    const auto clippedReflection = renderer.RenderToImage(front, size);
    Expect(count(clippedReflection, magenta) == 0 && clippedReflection.pixels_ != original.pixels_,
           "The reflected camera did not apply scene clipping");
    scene.SetClippingPlanes({});

    options.color_ = {0.32f, 0.55f, 0.72f, 1};
    options.resolution_scale_ = 0.5f;
    mirror->SetOptions(options);
    const auto reduced = renderer.RenderToImage(front, size);
    Expect(reduced.pixels_ != full.pixels_, "Mirror tint and scale did not affect its output");
    mirror->SetOptions({.color_ = {0.5f, 0.5f, 0.5f, 1}, .samples_ = 1});
    mirror->rotation_.y_ = 0.20f;
    mirror->scale_.Set(1.08f, 0.93f, 1.15f);
    const auto angled = renderer.RenderToImage(side, size);
    Expect(count(angled, magenta) > 30 && count(angled, green) == 0,
           "Oblique orthographic mirror lost a valid reflection or clipping coverage");
    for (const auto* image : {&original, &full, &reduced, &angled}) {
        atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    mirror->rotation_ = {};
    mirror->scale_.Set(1, 1, 1);
    mirror->SetOptions({.color_ = {0.5f, 0.5f, 0.5f, 1}, .samples_ = 4});
    const auto antialiased = renderer.RenderToImage(front, size);
    Expect(count(antialiased, magenta) > 30 && count(antialiased, green) == 0,
           "The multisampled mirror lost its GPU color resolve or oblique clipping");

    mirror->SetOptions({.color_ = {0.5f, 0.5f, 0.5f, 1}, .samples_ = 1});
    const auto otherCamera = renderer.RenderToImage(side, size);
    ViewGroup pair;
    pair.Add(SceneView{scene, perspective}).SetBounds({0, 0, size.width_, size.height_});
    pair.Add(SceneView{scene, ortho}).SetBounds({size.width_, 0, size.width_, size.height_});
    const PixelSize pairSize{2 * size.width_, size.height_};
    const auto shared = renderer.RenderToImage(pair, pairSize);
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < size.width_; ++x) {
            Expect(ReadPixel(shared, x, y) == ReadPixel(full, x, y) &&
                   ReadPixel(shared, x + size.width_, y) == ReadPixel(otherCamera, x, y),
                   "One View's reflected capture affected a sibling View");
        }
    }

    ViewGroup clipped;
    constexpr int crop = 17;
    clipped.Add(SceneView{scene, perspective}).SetBounds({-crop, 0, size.width_, size.height_});
    const auto partial = renderer.RenderToImage(clipped, {size.width_ - crop, size.height_});
    std::size_t mismatched = 0;
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < partial.size_.width_; ++x) {
            const auto a = ReadPixel(partial, x, y);
            const auto b = ReadPixel(full, x + crop, y);
            mismatched += std::abs(a[0] - b[0]) > 8 || std::abs(a[1] - b[1]) > 8 ||
                          std::abs(a[2] - b[2]) > 8;
        }
    }
    Expect(mismatched < 24, "Clipping a View shifted its mirrored projection");

    auto secondOptions   = mirror->Options();
    secondOptions.color_ = {0.15f, 0.35f, 0.85f, 1};
    auto second          = std::make_shared<Reflector>(Geometry::Plane(0.35f, 0.8f), secondOptions);
    second->position_.Set(1.85f, 1.35f, 0);
    scene.Add(second);
    Detail::Compositor planner;
    const auto&        plan      = planner.Build(pair, pairSize, 1, {});
    const auto         receivers = std::ranges::count_if(
        plan.draws_, [](const Detail::Draw& draw) { return draw.reflection_.has_value(); });
    Expect(
        receivers == 4 && plan.planar_scratch_.size() == 1,
        "Coplanar mirrors or sequential Views allocated redundant capture targets");
    planner.Finish(true);
    const auto reflectedPair = renderer.RenderToImage(pair, pairSize);
    Expect(reflectedPair.pixels_ != shared.pixels_, "The second mirror did not draw its tint");
    Expect(
        renderer.ComposeToImage(pair, pairSize).pixels_ == reflectedPair.pixels_,
        "Retained Views lost the shared capture during composition");
    second->visible_ = false;
    Expect(
        renderer.RenderToImage(pair, pairSize).pixels_ == shared.pixels_,
        "Removing a coplanar mirror changed the remaining reflection");

    if (renderer.SupportsScreenSpaceAmbientOcclusion()) {
        /*
         * Two coplanar panels share one capture on opposite sides of the opaque
         * resolve. Their baked reflection has no ambient-occlusion response.
         */
        Scene split;
        split.background_ = Color{0.24f, 0.59f, 0.76f, 1};

        /*
         * The planner skips AO without an opaque lit surface. Keep a lit panel
         * away from both mirror sample points and draw it before the mirrors.
         */
        const auto lit =
            split.CreateChild<Mesh>(Geometry::Plane(0.15f, 0.15f), MeshStandardMaterial{});
        lit->position_.y_      = 0.55f;
        lit->render_order_     = -1;
        const auto       panel = Geometry::Plane(0.75f, 1.4f);
        ReflectorOptions settings;
        settings.color_               = {0.81f, 0.28f, 0.66f, 1};
        settings.samples_             = 1;
        auto left                     = split.CreateChild<Reflector>(panel, settings);
        left->position_.x_            = -0.5f;
        settings.color_.a_            = 0.5f;
        auto right                    = split.CreateChild<Reflector>(panel, settings);
        right->position_.x_           = 0.5f;
        right->material_.transparent_ = true;
        OrthographicCamera splitCamera{-1, 1, 0.75f, -0.75f, 0.1f, 10};
        splitCamera.position_.z_ = 3;
        const SceneView splitView{split, splitCamera};
        const auto      before = renderer.RenderToImage(splitView, size);
        split.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});

        /*
         * Verify that this fixture crosses the full-screen resolve with the same
         * native capture. Drawing either panel with a different camera can hide the bug.
         */
        const auto& splitFrame = planner.Build(splitView, size, 1, {});
        const auto  main       = std::ranges::find_if(splitFrame.passes_, [](const auto& pass) {
            const auto* draw = std::get_if<Detail::DrawPass>(&pass);
            return draw && draw->screen_lighting_.has_value();
        });
        Expect(main != splitFrame.passes_.end(), "Expected the opaque screen-lighting resolve");
        const auto& beauty   = std::get<Detail::DrawPass>(*main);
        const auto  boundary = beauty.OpaqueEnd();
        Expect(
            boundary == beauty.first_ + 2 && beauty.count_ == 3 &&
                splitFrame.draws_[boundary - 1].reflection_ &&
                splitFrame.draws_[boundary - 1].reflection_ ==
                    splitFrame.draws_[boundary].reflection_,
            "Expected adjacent opaque and translucent mirrors sharing one capture");
        planner.Finish(true);

        /*
         * Allow two byte values of rounding when the opaque resolve changes precision.
         */
        const auto    after      = renderer.RenderToImage(splitView, size);
        constexpr int kReceiverX = 96;
        constexpr int kReceiverY = 48;
        const auto    expected   = ReadPixel(before, kReceiverX, kReceiverY);
        Expect(
            expected != ReadPixel(before, 64, kReceiverY), "The translucent mirror is invisible");
        ExpectPixel(after, kReceiverX, kReceiverY, expected);
    }
    return atlas;
}

/**
 * @brief Capture the reflected height cutoff, squared fade and camera-angle coefficient.
 * @param renderer Native rendering device used for the ground-reflection comparison.
 * @return Rows matching the Three.js ReflectorForSSRPass fixture.
 */
XOS::Nerion::Image CaptureDepthMirror(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{128, 96};
    Scene               scene;
    scene.background_ = Color{0.065f, 0.09f, 0.12f, 1};
    const auto box    = [&](Vec3 size, Vec3 position, Color color) {
        auto mesh = std::make_shared<Mesh>(
            Geometry::Box(size.x_, size.y_, size.z_), MeshBasicMaterial{color});
        mesh->position_ = position;
        scene.Add(mesh);
    };
    // The opaque slab supplies the underlying floor color and lies behind the reflection plane.
    box({10, 0.16f, 12}, {0, -0.12f, 0}, {0.18f, 0.24f, 0.30f, 1});
    box({0.94f, 0.72f, 0.85f}, {-1.10f, 0.52f, -1.42f}, {0.91f, 0.05f, 0.62f, 1});
    box({0.94f, 0.90f, 0.85f}, {1.18f, 1.30f, -1.48f}, {0.15f, 0.88f, 0.08f, 1});
    ReflectorOptions options{
        .color_ = {0.5f, 0.5f, 0.5f, 1},
          .samples_ = 1
    };
    options.depth_fade_  = ReflectorDepthFade{4, 0.8f, false, false};
    auto mirror          = std::make_shared<Reflector>(Geometry::Plane(8, 10), options);
    mirror->rotation_.x_ = -std::numbers::pi_v<float> * 0.5f;
    scene.Add(mirror);
    PerspectiveCamera camera{45, 0.15f, 24};
    camera.position_.Set(0, 2.7f, 5.35f);
    camera.LookAt(0, 0.3f, -1.25f);
    SceneView view{scene, camera};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    mirror->visible_                           = false;
    const auto baseline                        = renderer.RenderToImage(view, size);
    mirror->visible_                           = true;
    const auto hardRange                       = renderer.RenderToImage(view, size);
    options.depth_fade_->distance_attenuation_ = true;
    mirror->SetOptions(options);
    const auto distance           = renderer.RenderToImage(view, size);
    options.depth_fade_->fresnel_ = true;
    mirror->SetOptions(options);
    const auto grazing  = renderer.RenderToImage(view, size);
    options.depth_fade_ = ReflectorDepthFade{0.68f, 0.8f, false, false};
    mirror->SetOptions(options);
    const auto cutoff         = renderer.RenderToImage(view, size);
    options.resolution_scale_ = 0.5f;
    options.depth_fade_       = ReflectorDepthFade{4, 0.8f, true, false};
    mirror->SetOptions(options);
    const auto smaller = renderer.RenderToImage(view, size);

    // Both reflected objects must contribute at full range. The short cutoff leaves only
    // the lower face of the low box, and camera-angle fading reduces the distance-only image.
    const auto energy = [&](const Image& image, int x0, int x1) {
        unsigned delta = 0;
        for (int y = 0; y < size.height_; ++y) {
            for (int x = x0; x < x1; ++x) {
                const auto a = ReadPixel(image, x, y);
                const auto b = ReadPixel(baseline, x, y);
                for (unsigned channel = 0; channel < 3; ++channel) {
                    delta += static_cast<unsigned>(std::abs(a[channel] - b[channel]));
                }
            }
        }
        return delta;
    };
    const int center = size.width_ / 2;
    Expect(
        energy(hardRange, 0, center) > 1000 && energy(hardRange, center, size.width_) > 1000,
        "Depth-fading mirror failed to reflect both boxes");
    Expect(
        energy(cutoff, 0, center) > 100 && energy(cutoff, center, size.width_) == 0,
        "Mirror depth cutoff kept the high box or rejected all of the low box");
    Expect(
        energy(grazing, 0, size.width_) < energy(distance, 0, size.width_) &&
            energy(distance, 0, size.width_) < energy(hardRange, 0, size.width_),
        "Depth and grazing-angle controls did not reduce reflected radiance");
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == smaller.pixels_,
        "Retained depth-fade View changed during composition");

    // Keep both source boxes above the plane while excluding the entire mirror receiver.
    scene.SetClippingPlanes(std::array{ClippingPlane{{0, 1, 0}, -0.05f}});
    const auto clippedMirror = renderer.RenderToImage(view, size);
    mirror->visible_ = false;
    const auto clippedFloor = renderer.RenderToImage(view, size);
    mirror->visible_ = true;
    Expect(clippedMirror.pixels_ == clippedFloor.pixels_,
           "A depth-fade mirror survived on the rejected side of a scene plane");
    scene.SetClippingPlanes({});

    // SSR reads beauty depth with the mirror in place, but the mirror cannot be a receiver.
    SsrOptions ssr;
    ssr.output_ = SsrOptions::Output::DEPTH;
    view.SetPostEffects({PostEffect::Ssr(ssr)});
    const auto depthWithMirror    = renderer.RenderToImage(view, size);
    mirror->visible_              = false;
    const auto depthWithoutMirror = renderer.RenderToImage(view, size);
    mirror->visible_              = true;
    Expect(
        depthWithMirror.pixels_ != depthWithoutMirror.pixels_,
        "SSR depth did not include the blended mirror");
    ssr.output_   = SsrOptions::Output::SELECTION;
    ssr.selected_ = std::vector<std::weak_ptr<const Object3D>>{mirror};
    view.SetPostEffects({PostEffect::Ssr(ssr)});
    const auto selection = renderer.RenderToImage(view, size);
    for (std::size_t i = 0; i < selection.pixels_.size(); i += 4) {
        Expect(selection.pixels_[i] == 0, "A depth mirror entered the SSR receiver selection");
    }
    ssr.selected_.reset();
    ssr.output_ = SsrOptions::Output::DEPTH;
    view.SetPostEffects({PostEffect::Ssao(), PostEffect::Ssr(ssr)});
    auto coplanar       = std::make_shared<Reflector>(mirror->GetGeometry(), options);
    coplanar->rotation_ = mirror->rotation_;
    // Sharing a depth image must not require identical alpha on every piece of a mirror.
    options.depth_fade_->opacity_ = 0.42f;
    coplanar->SetOptions(options);
    scene.Add(coplanar);
    Detail::Compositor planner;
    const auto&        plan     = planner.Build(view, size, 1, {});
    const bool         separate = std::ranges::any_of(plan.passes_, [&](const auto& pass) {
        const auto* effect = std::get_if<Detail::OcclusionPass>(&pass);
        return effect && effect->normals_ && *effect->normals_ != effect->depth_ &&
               plan.targets_[effect->depth_].sample_depth_;
    });
    Expect(separate, "SSR and AO did not retain separate depth and normal inputs");
    Expect(
        plan.planar_scratch_.size() == 1 && plan.planar_depth_.size() == 2,
        "Coplanar depth mirrors did not share their color and depth capture");
    planner.Finish(true);
    view.SetPostEffects({});
    const auto both    = renderer.RenderToImage(view, size);
    coplanar->visible_ = false;
    const auto one     = renderer.RenderToImage(view, size);
    Expect(both.pixels_ != one.pixels_ && one.pixels_ == smaller.pixels_,
           "Sharing the depth capture changed the mirrors' independent opacity");
    Image atlas{
        {size.width_, size.height_ * 6},
        {}
    };
    for (const auto* image : {&baseline, &hardRange, &distance, &grazing, &cutoff, &smaller}) {
        atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    return atlas;
}

/**
 * @brief Verify contact AO, sampled alpha and scratch reuse on the supporting backends.
 * @param renderer Device used for standalone and sibling-View captures.
 */
void TestAmbientOcclusion(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    if (!renderer.SupportsScreenSpaceAmbientOcclusion()) {
        return;
    }
    constexpr PixelSize size{481, 321};
    Scene scene;
    const auto camera = sample::ConfigureIndirectLight(scene);
    scene.background_.reset();
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const SceneView view{scene, camera};
    const auto direct = renderer.RenderToImage(view, size);
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
    const auto filtered = renderer.RenderToImage(view, size);
    std::size_t darkened = 0;
    // AO removes energy only, and coverage must stay identical across the surface guides.
    for (std::size_t i = 0; i < direct.pixels_.size(); i += 4) {
        darkened += int(filtered.pixels_[i]) + 3 < direct.pixels_[i];
        Expect(filtered.pixels_[i + 3] == direct.pixels_[i + 3], "AO modified View coverage");
        for (unsigned channel = 0; channel < 3; ++channel) {
            Expect(filtered.pixels_[i + channel] <= int(direct.pixels_[i + channel]) + 1,
                   "AO added scene radiance");
        }
    }
    Expect(darkened > 80, "Ambient contact occlusion did not darken the fixture");
    SceneView quarter{scene, camera};
    quarter.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{.downsample_ = 4});
    Expect(renderer.RenderToImage(quarter, size).pixels_ != filtered.pixels_,
           "The quarter-resolution setting did not alter the AO footprint");

    // Equal-size sibling Views share scratch. Give each its own strength so swapped input
    // bindings or a resolve that reuses the prior view's result cannot pass.
    const ScreenSpaceAmbientOcclusionOptions weaker{.strength_ = 0.35f};
    SceneView singleWeak{scene, camera};
    singleWeak.SetScreenSpaceAmbientOcclusion(weaker);
    const auto weak = renderer.RenderToImage(singleWeak, size);
    ViewGroup pair;
    pair.Add(SceneView{scene, camera}).SetBounds({0, 0, size.width_, size.height_});
    auto& right = pair.Add(SceneView{scene, camera});
    right.SetBounds({size.width_, 0, size.width_, size.height_});
    right.SetScreenSpaceAmbientOcclusion(weaker);
    const auto combined = renderer.RenderToImage(pair, {size.width_ * 2, size.height_});
    for (int y = 0; y < size.height_; ++y) {
        for (int x = 0; x < size.width_; ++x) {
            Expect(ReadPixel(combined, x, y) == ReadPixel(filtered, x, y) &&
                   ReadPixel(combined, x + size.width_, y) == ReadPixel(weak, x, y),
                   "An AO pass changed its sibling View's pixels");
        }
    }
    quarter.SetScreenSpaceAmbientOcclusion(std::nullopt);
    Expect(renderer.RenderToImage(quarter, size).pixels_ == direct.pixels_,
           "The View effect override did not restore the original render");

    // A thin, tinted pane covers the fixture and must capture the opaque image after AO.
    MeshStandardMaterial glass;
    glass.ior_                  = 1.0f;
    glass.transmission_         = 1.0f;
    glass.roughness_            = 0.0f;
    glass.specular_intensity_   = 0.0f;
    glass.thickness_            = 1.0f;
    glass.attenuation_distance_ = 1.0f;
    glass.attenuation_color_    = {0.65f, 0.78f, 1.0f, 1.0f};
    const auto pane = std::make_shared<Mesh>(Geometry::Box(), glass);
    pane->position_.Set(0, 1.5f, 3.25f);
    pane->scale_.Set(8, 6, 0.02f);
    scene.Add(pane);
    const auto clearPane = renderer.RenderToImage(quarter, size);
    const auto shadedPane = renderer.RenderToImage(view, size);
    std::size_t tinted = 0;
    std::size_t shaded = 0;
    for (std::size_t i = 0; i < clearPane.pixels_.size(); i += 4) {
        if (direct.pixels_[i + 3] == 255 && int(clearPane.pixels_[i]) + 5 < direct.pixels_[i]) {
            ++tinted;
            shaded += int(shadedPane.pixels_[i]) + 2 < clearPane.pixels_[i];
        }
        Expect(shadedPane.pixels_[i + 3] == clearPane.pixels_[i + 3],
               "AO changed transmissive coverage");
    }
    Expect(tinted > 1000 && shaded > 80, "Transmission did not sample the AO-resolved opaque view");

    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    std::cout << "Scene AO darkening, alpha, View reuse and glass backdrop ordering passed\n";
}

/**
 * @brief Verify that scene-wide GI, AO and SSR act independently and preserve View alpha.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestScreenLighting(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    if (!renderer.SupportsScreenSpaceIndirectLight() ||
        !renderer.SupportsScreenSpaceAmbientOcclusion()) {
        return;
    }
    Scene      scene;
    const auto camera = sample::ConfigureIndirectLight(scene);
    scene.background_.reset();
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const SceneView     view{scene, camera};
    constexpr PixelSize size{961, 641};
    const auto          baseline = renderer.RenderToImage(view, size);
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    const auto gi = renderer.RenderToImage(view, size);
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
    const auto ao = renderer.RenderToImage(view, size);
    // The center ceramic face has a smooth horizontal AO gradient. Measure only the AO change to
    // avoid charging texture, lighting, or quantization in the original render to the filter.
    double squaredVariation = 0;
    for (int y = 342; y < 368; ++y) {
        for (int x = 442; x < 522; ++x) {
            const int delta = int(ReadPixel(ao, x, y)[0]) - ReadPixel(baseline, x, y)[0];
            const int next  = int(ReadPixel(ao, x + 1, y)[0]) - ReadPixel(baseline, x + 1, y)[0];
            squaredVariation += (next - delta) * (next - delta);
        }
    }
    Expect(squaredVariation / (26 * 80) < 0.25, "AO left visible grain on the ceramic face");
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    const bool supportsSsr = renderer.SupportsScreenSpaceReflections();
    const auto ssr         = [&] {
        if (supportsSsr) {
            scene.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{});
            return renderer.RenderToImage(view, size);
        }
        return baseline;
    }();
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
    const auto  combined = renderer.RenderToImage(view, size);
    std::size_t warm = 0, cool = 0, darkened = 0, reflected = 0;
    for (std::size_t i = 0; i < baseline.pixels_.size(); i += 4) {
        const int redGain  = int(gi.pixels_[i]) - baseline.pixels_[i];
        const int blueGain = int(gi.pixels_[i + 2]) - baseline.pixels_[i + 2];
        warm += redGain > 7 && redGain > blueGain + 6;
        cool += blueGain > 7 && blueGain > redGain + 6;
        darkened += int(ao.pixels_[i]) + 3 < baseline.pixels_[i];
        reflected += int(ssr.pixels_[i]) > int(baseline.pixels_[i]) + 6;
        Expect(combined.pixels_[i + 3] == baseline.pixels_[i + 3], "Screen lighting changed alpha");
        Expect(int(ao.pixels_[i]) <= int(baseline.pixels_[i]) + 1, "AO added radiance");
    }
    std::cout << "Screen lighting pixels: warm " << warm << ", cool " << cool << ", occluded "
              << darkened << ", reflected " << reflected << '\n';
    Expect(
        warm > 100 && cool > 100,
        "Visible red and blue emitters failed to illuminate nearby surfaces");
    Expect(darkened > 100, "Ambient contact occlusion failed to darken the fixture");
    if (supportsSsr) {
        Expect(reflected > 25, "Scene-level SSR failed to reflect the fixture");
    }
    Expect(
        combined.pixels_ != gi.pixels_ && combined.pixels_ != ao.pixels_ &&
            (!supportsSsr || combined.pixels_ != ssr.pixels_),
        "Combined screen passes did not apply each contribution");

    SceneView overrideView{scene, camera};
    overrideView.SetScreenSpaceIndirectLight(std::nullopt);
    overrideView.SetScreenSpaceAmbientOcclusion(std::nullopt);
    overrideView.SetScreenSpaceReflections(std::nullopt);
    Expect(
        renderer.RenderToImage(overrideView, size).pixels_ == baseline.pixels_,
        "Per-View overrides did not disable the scene's effects");
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.strength_ = 0});
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{.strength_ = 0});
    scene.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{.strength_ = 0});
    Expect(
        renderer.RenderToImage(view, size).pixels_ == baseline.pixels_,
        "Zero strength must restore the default opaque render");
    renderer.SetTransparentBackground(false);
}

/**
 * @brief Check the direct-light estimate and its interaction with ambient fill and View overrides.
 * @details Reuse the same Scene so a stale pass or a mutated quality preset fails on reentry.
 */
void TestScreenDiffuseReturns() {
    using namespace XOS::Nerion;
    Scene              scene;
    PerspectiveCamera  camera{45, 0.1f, 30};
    const auto         fill = std::make_shared<AmbientLight>();
    SceneView          view{scene, camera};
    Detail::Compositor planner;
    camera.position_.Set(0, 0, 4);
    scene.Add(std::make_shared<Mesh>(Geometry::Box(), MeshStandardMaterial{}));
    scene.Add(std::make_shared<DirectionalLight>());
    scene.Add(fill);
    scene.SetHighQualityRendering();

    /*
     * Inspect the actual diffuse pass. Missing GI must fail even when the expected
     * value is false, since disabling extra returns should preserve the first bounce.
     */
    const auto check = [&](bool expected) {
        const auto& frame = planner.Build(view, {481, 321}, 1, {});
        Expect(std::ranges::any_of(frame.passes_, [&](const auto& operation) {
                   const auto* draw = std::get_if<Detail::DrawPass>(&operation);
                   return draw && draw->screen_lighting_ && draw->screen_lighting_->indirect_ &&
                          draw->screen_lighting_->indirect_->screen_diffuse_multibounce_ == expected;
               }),
               "Diffuse returns must follow the effective lighting of this View");
        planner.Finish(false);
    };

    /*
     * Ambient fill and IBL each supply indirect energy. Removing both must restore
     * the direct-light estimate without requiring another change to the preset.
     */
    check(false);
    scene.Remove(*fill);
    check(true);
    scene.environment_ = Environment::Studio();
    check(false);
    scene.environment_.reset();
    check(true);

    auto options = *scene.ScreenSpaceIndirectLight();
    options.screen_diffuse_multibounce_ = false;
    view.SetScreenSpaceIndirectLight(options);
    check(false);
    Expect(scene.ScreenSpaceIndirectLight()->screen_diffuse_multibounce_,
           "A View override must leave the Scene preset intact");
}

/**
 * @brief Verify the quality preset's raster output, per-View bypass and restart.
 * @param renderer Renderer instance used by the test and its history updates.
 */
void TestHighQualityRendering(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    TestScreenDiffuseReturns();
    Scene               scene;
    const auto          camera = sample::ConfigureIndirectLight(scene);
    constexpr PixelSize size{481, 321};
    scene.background_.reset();
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const SceneView view{scene, camera};
    const auto      ordinary = renderer.RenderToImage(view, size);
    Expect(
        scene.GetRenderQuality() == RenderQuality::NORMAL, "A new Scene must use normal quality");
    scene.SetRenderQuality(RenderQuality::HIGH);
    Expect(
        scene.GetRenderQuality() == RenderQuality::HIGH,
        "The selected high-quality preset must be reported");

    // Exercise both sides of the trace budget without allocating a large GPU attachment.
    Detail::Compositor planner;
    for (const auto& [extent, downsample] : {
             std::pair{                 size, 2u},
             std::pair{PixelSize{1920, 1280}, 4u}
    }) {
        const auto& frame = planner.Build(view, extent, 1, {});
        Expect(std::ranges::any_of(frame.passes_, [&](const auto& operation) {
                   const auto* draw = std::get_if<Detail::DrawPass>(&operation);
                   return draw && draw->screen_lighting_ && draw->screen_lighting_->indirect_ &&
                          draw->screen_lighting_->indirect_->downsample_ == downsample;
               }),
               "High quality must select the GI grid from the View's raster extent");
        planner.Finish(false);
    }

    const auto first = renderer.RenderToImage(view, size);
    const auto next  = renderer.RenderToImage(view, size);
    const bool supported = renderer.SupportsScreenSpaceAmbientOcclusion();
    Expect(first.pixels_ != ordinary.pixels_,
           "The high-quality preset did not affect extended directional shadows or screen lighting");
    for (std::size_t i = 3; i < ordinary.pixels_.size(); i += 4) {
        Expect(first.pixels_[i] == ordinary.pixels_[i] && next.pixels_[i] == ordinary.pixels_[i],
               "Temporal screen lighting changed scene coverage");
    }
    if (supported) {
        // Use a new View so each comparison starts without an accepted history atlas.
        auto spiral = *scene.ScreenSpaceAmbientOcclusion();
        Expect(spiral.horizon_visibility_, "High quality must select the horizon gather");
        spiral.horizon_visibility_ = false;
        SceneView spiralView{scene, camera};
        spiralView.SetScreenSpaceAmbientOcclusion(spiral);
        const auto spiralFrame = renderer.RenderToImage(spiralView, size);
        Expect(
            spiralFrame.pixels_ != first.pixels_, "The horizon gather did not change contact AO");
        for (std::size_t i = 3; i < ordinary.pixels_.size(); i += 4) {
            Expect(
                first.pixels_[i] == spiralFrame.pixels_[i],
                "Switching AO gathers changed scene coverage");
        }

        // An orthographic slice uses parallel eye vectors. Check AO in isolation so GI
        // and reflections cannot hide a bad depth reconstruction or change in coverage.
        OrthographicCamera ortho{-3.2f, 3.2f, 2.13f, -2.13f, 0.1f, 30};
        ortho.position_ = camera.position_;
        ortho.LookAt(0, 0.60f, -0.48f);
        SceneView contact{scene, ortho};
        contact.SetScreenSpaceIndirectLight(std::nullopt);
        contact.SetScreenSpaceReflections(std::nullopt);
        const auto occluded = renderer.RenderToImage(contact, size);
        contact.SetScreenSpaceAmbientOcclusion(std::nullopt);
        const auto  open     = renderer.RenderToImage(contact, size);
        std::size_t contacts = 0;
        for (std::size_t i = 0; i < open.pixels_.size(); i += 4) {
            contacts += int(occluded.pixels_[i]) + 2 < open.pixels_[i];
            Expect(
                occluded.pixels_[i + 3] == open.pixels_[i + 3],
                "Orthographic horizon AO changed scene coverage");
            for (unsigned channel = 0; channel < 3; ++channel) {
                Expect(
                    occluded.pixels_[i + channel] <= int(open.pixels_[i + channel]) + 1,
                    "Orthographic horizon AO added scene radiance");
            }
        }
        Expect(contacts > 80, "Orthographic horizon AO did not find enough contacts");
    }

    if (renderer.SupportsScreenSpaceReflections()) {
        auto narrow                         = *scene.ScreenSpaceReflections();
        narrow.prefilter_rough_reflections_ = false;
        SceneView unfiltered{scene, camera};
        unfiltered.SetScreenSpaceReflections(narrow);
        Expect(
            renderer.RenderToImage(unfiltered, size).pixels_ != first.pixels_,
            "Rough reflection prefilter must alter the reflective floor");
    }

    SceneView bypass{scene, camera};
    bypass.SetScreenSpaceIndirectLight(std::nullopt);
    bypass.SetScreenSpaceAmbientOcclusion(std::nullopt);
    bypass.SetScreenSpaceReflections(std::nullopt);
    // Screen-space effects and forward shadows have independent overrides on the same View.
    const auto softShadowsOnly = renderer.RenderToImage(bypass, size);
    Expect(softShadowsOnly.pixels_ != ordinary.pixels_, "The high-quality shadow disk was bypassed");
    bypass.SetHighQualityShadows(false);
    Expect(
        renderer.RenderToImage(bypass, size).pixels_ == ordinary.pixels_,
        "Explicit View bypass must take precedence over the Scene quality preset");
    bypass.SetHighQualityShadows(std::nullopt);
    Expect(renderer.RenderToImage(bypass, size).pixels_ == softShadowsOnly.pixels_,
           "Restoring shadow inheritance did not restore the scene filter");
    scene.SetRenderQuality(RenderQuality::NORMAL);
    Expect(
        renderer.RenderToImage(view, size).pixels_ == ordinary.pixels_,
        "Turning off high quality did not restore the baseline image");
    scene.SetHighQualityRendering();
    Expect(
        scene.GetRenderQuality() == RenderQuality::HIGH,
        "The Boolean shorthand must select the same high-quality preset");
    Expect(
        renderer.RenderToImage(view, size).pixels_ == first.pixels_,
        "Re-enabling high quality must not reuse old lighting history");

    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    std::cout << "High-quality rendering toggle, coverage, View bypass and restart passed\n";
}

/**
 * @brief Verifies that offscreen, occluded emission responds to world-space geometry.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestOffscreenEmission(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    if (!renderer.SupportsScreenSpaceIndirectLight()) {
        return;
    }
    Scene      scene;
    const auto receiver = std::make_shared<Mesh>(sample::GlassPlane(3, 2), MeshStandardMaterial{});
    scene.Add(receiver);

    MeshStandardMaterial luminous;
    luminous.emissive_           = {1, 0, 0, 1};
    luminous.emissive_intensity_ = 8;
    const auto source = std::make_shared<Mesh>(Geometry::Box(0.6f, 1.2f, 0.4f), luminous);
    source->position_.Set(2.1f, 0, 0.85f);
    scene.Add(source);

    const auto blocker = std::make_shared<Mesh>(Geometry::Box(0.12f, 1.7f, 1.3f));
    blocker->position_.Set(1.58f, 0, 0.48f);
    blocker->visible_ = false;
    scene.Add(blocker);

    // Force the hierarchy path with separated meshes while keeping the relevant blocker in
    // the light segment. Traversal must still find it after missing other subtrees.
    const auto decoy = Geometry::Box(0.2f, 0.3f, 0.4f);
    for (unsigned index = 0; index < 12; ++index) {
        auto other = std::make_shared<Mesh>(decoy);
        other->position_.Set(index < 6 ? -8.0f : 8.0f, float(index % 6) * 0.8f - 2, -2);
        scene.Add(std::move(other));
    }

    const OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0, 8};
    const SceneView          view{scene, camera};
    constexpr PixelSize      size{160, 100};
    renderer.SetOutputTransform({.linear_hdr_ = true});
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.mesh_emitters_ = false});
    const auto screenOnly = renderer.RenderToImage(view, size);
    ExpectPixel(screenOnly, 140, 50, {0, 0, 0, 255});

    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    const auto lit    = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    blocker->visible_ = true;
    const auto shadow = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    Expect(
        lit[0] > 20 && shadow[0] + 12 < lit[0],
        "Offscreen emission failed to light the receiver or respond to a blocker");

    // Slide the offscreen blocker out of the light path and back without changing visibility.
    // This exercises the rebuilt world-space visibility data across consecutive frames.
    blocker->position_.y_ = 3.0f;
    const auto opened = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    blocker->position_.y_ = 0.0f;
    const auto closed = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    Expect(opened == lit && closed == shadow,
           "Moving the offscreen blocker left stale indirect irradiance");

    // The world gather must honor the same color-write policy as rasterized emission.
    blocker->visible_ = false;
    source->material_.color_write_ = false;
    ExpectPixel(renderer.RenderToImage(view, size), 140, 50, {0, 0, 0, 255});
    source->material_.color_write_ = true;

    // Transmission captures the lit opaque View after diffuse resolve. This pane's red
    // absorption makes the sampled result distinguishable from the unfiltered receiver.
    MeshStandardMaterial glass;
    glass.ior_                  = 1;
    glass.transmission_         = 1;
    glass.roughness_            = 0;
    glass.specular_intensity_   = 0;
    glass.thickness_            = 1;
    glass.attenuation_distance_ = 1;
    glass.attenuation_color_    = {0.72f, 0.85f, 1, 1};
    const auto pane             = std::make_shared<Mesh>(Geometry::Box(3.2f, 2.2f, 0.02f), glass);
    pane->position_.Set(0, 0, 1.6f);
    scene.Add(pane);
    const auto throughGlass = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    const auto unlitGlass = ReadPixel(renderer.RenderToImage(view, size), 140, 50);
    Expect(
        unlitGlass[0] + 15 < throughGlass[0] && throughGlass[0] + 5 < lit[0] &&
            throughGlass[3] == unlitGlass[3],
        "Glass failed to capture the diffuse-resolved opaque image");
    renderer.SetOutputTransform({});
    std::cout << "Offscreen red irradiance / occluded: " << lit[0] << " / " << shadow[0] << '\n';
}

/**
 * @brief Verify effect order, retained View composition, and color and coverage on the GPU.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestPostEffects(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Scene scene;
    test::PopulateFxaaScene(scene);
    PerspectiveCamera camera{48, 0.1f, 50};
    camera.position_.z_ = 5;
    SceneView           view{scene, camera};
    constexpr PixelSize size{96, 72};
    renderer.UpdateView(view, size);
    const auto unfiltered = renderer.ComposeToImage(view, size);
    scene.SetPostEffects({PostEffect::FXAA});
    const auto sceneFxaa = renderer.ComposeToImage(view, size);
    Expect(sceneFxaa.pixels_ != unfiltered.pixels_, "Scene FXAA did not affect the inherited View");
    view.SetPostEffects({});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == unfiltered.pixels_,
        "An explicit empty stack did not disable inherited FXAA");
    scene.SetPostEffects({});
    view.SetPostEffects({PostEffect::FXAA});
    const auto viewFxaa = renderer.ComposeToImage(view, size);
    Expect(viewFxaa.pixels_ != unfiltered.pixels_, "View FXAA did not change triangle edges");
    view.SetPostEffects({});
    renderer.SetPostEffects({PostEffect::FXAA});
    const auto frameFxaa = renderer.ComposeToImage(view, size);
    Expect(frameFxaa.pixels_ == viewFxaa.pixels_, "View and frame FXAA disagree on the same image");
    renderer.SetPostEffects({PostEffect::FXAA, PostEffect::FXAA, PostEffect::FXAA});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ != frameFxaa.pixels_,
        "Chained FXAA passes did not process the previous stage");
    renderer.SetPostEffects({});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == unfiltered.pixels_,
        "Disabling FXAA should reuse the original View image");

    // Each configured operator must execute on the retained source, including non-default controls.
    view.SetPostEffects({});
    const std::array effects{
        PostEffect::Vignette(0.9f, 1.0f),
        PostEffect::Sepia(0.6f),
        PostEffect::RgbShift(0.015f, 0.5f),
        PostEffect{PostEffect::LUMINOSITY},
        PostEffect::BrightnessContrast(0.08f, 0.15f),
        PostEffect::HueSaturation(0.3f, -0.2f),
        PostEffect::DotScreen(0.65f, 1.3f),
        PostEffect::Pixelate(7),
        PostEffect::Sobel(0.8f),
        PostEffect::Colorify(0.9f, 0.7f, 0.5f),
        PostEffect::GaussianBlur(0, 1),
        PostEffect::Bloom(0.75f, 4, 2),
        PostEffect::FilmAt(0.23f, 0.35f)};
    for (const auto& effect : effects) {
        view.SetPostEffects({effect});
        if (renderer.ComposeToImage(view, size).pixels_ == unfiltered.pixels_) {
            throw std::runtime_error(
                "Configured post-process operator did not change the source: " +
                std::to_string(effect.kind_));
        }
    }
    view.SetPostEffects({PostEffect::FilmAt(0.23f, 0.35f, true)});
    const auto film = renderer.ComposeToImage(view, size);
    Expect(
        renderer.ComposeToImage(view, size).pixels_ == film.pixels_,
        "A fixed film phase changed between submissions");
    for (std::size_t i = 0; i < film.pixels_.size(); i += 4) {
        Expect(
            film.pixels_[i] == film.pixels_[i + 1] && film.pixels_[i] == film.pixels_[i + 2] &&
                film.pixels_[i + 3] == unfiltered.pixels_[i + 3],
            "Monochrome film grain changed coverage or left residual color");
    }
    view.SetPostEffects({PostEffect::FilmAt(0.43f, 0.35f, true)});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ != film.pixels_,
        "Film phase did not change the grain pattern");
    view.SetPostEffects({PostEffect{PostEffect::LUMINOSITY}, PostEffect::Colorify(1, 0, 0)});
    const auto tinted = renderer.ComposeToImage(view, size);
    for (std::size_t i = 0; i < tinted.pixels_.size(); i += 4) {
        Expect(
            tinted.pixels_[i + 1] == 0 && tinted.pixels_[i + 2] == 0 &&
                tinted.pixels_[i + 3] == unfiltered.pixels_[i + 3],
            "Color stack order or output coverage differed");
    }
    view.SetPostEffects({});

    // A uniform field is unchanged by either normalized blur. The reference then adds
    // the blurred RGB using source-alpha blending, which contributes strength squared.
    Scene uniform;
    uniform.background_ = Color{64.0f / 255, 96.0f / 255, 32.0f / 255, 1};
    SceneView uniformView{uniform, camera};
    uniform.SetPostEffects({PostEffect::Bloom(0.75f)});
    ExpectPixel(renderer.RenderToImage(uniformView, {33, 25}), 16, 12, {100, 150, 50, 255});
    uniform.SetPostEffects({PostEffect::Bloom(0)});
    ExpectPixel(renderer.RenderToImage(uniformView, {33, 25}), 16, 12, {64, 96, 32, 255});

    // Both children can borrow the same scratch, but each must be committed to the frame before
    // the next child overwrites that scratch.
    Scene second;
    second.background_ = Color{32.0f / 255, 64.0f / 255, 96.0f / 255, 1};
    ViewGroup siblings;
    auto&     left  = siblings.Add(SceneView{uniform, camera});
    auto&     right = siblings.Add(SceneView{second, camera});
    left.SetBounds({0, 0, 33, 25});
    right.SetBounds({33, 0, 33, 25});
    left.SetPostEffects({PostEffect::Bloom(0.75f)});
    right.SetPostEffects({PostEffect::Bloom(0.75f)});
    const auto tiled = renderer.RenderToImage(siblings, {66, 25});
    ExpectPixel(tiled, 16, 12, {100, 150, 50, 255});
    ExpectPixel(tiled, 49, 12, {50, 100, 150, 255});

    // HDR Bloom must increase unclamped scene values before the output curve is applied.
    uniform.SetPostEffects({});
    uniform.background_ = Color{2, 0.5f, 0.25f, 1};
    renderer.SetOutputTransform({ToneMapping::REINHARD});
    renderer.SetPostEffects({PostEffect::Bloom(0.75f), PostEffect::OUTPUT});
    const auto hdrBloom = renderer.RenderToImage(uniformView, {33, 25});
    ExpectPixel(hdrBloom, 16, 12, {193, 112, 72, 255});
    renderer.SetPostEffects({PostEffect::OUTPUT, PostEffect::Bloom(0.75f)});
    Expect(
        renderer.RenderToImage(uniformView, {33, 25}).pixels_ != hdrBloom.pixels_,
        "Changing the position of Output did not change Bloom's working color space");
    renderer.SetPostEffects({});

    // View effects write a floating-point target before the frame's output conversion.
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.UpdateView(view, size);
    const auto hdrInput = renderer.ComposeToImage(view, size);
    view.SetPostEffects({PostEffect::FXAA});
    Expect(
        renderer.ComposeToImage(view, size).pixels_ != hdrInput.pixels_,
        "FXAA did not process the floating-point View target");
    renderer.SetOutputTransform({});
    std::cout << "Per-View and frame effects, chained FXAA, Bloom reuse, and Film passed\n";
}

/**
 * @brief Verify native depth of field and capture the same fixture as Three.js r187.
 * @param renderer Device used for the headless capture.
 * @param orthographic Exercise linear depth instead of perspective depth.
 * @return Top-down image of the focused middle plane and two defocused planes.
 */
XOS::Nerion::Image TestBokeh(XOS::Nerion::Isolated& renderer, bool orthographic) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{256, 144};
    constexpr float kAspect = static_cast<float>(kSize.width_) / kSize.height_;
    constexpr std::array kColors{
        Color{246.0f / 255, 132.0f / 255, 38.0f / 255, 1},
        Color{82.0f / 255, 218.0f / 255, 116.0f / 255, 1},
        Color{47.0f / 255, 154.0f / 255, 248.0f / 255, 1}};
    Scene              scene;
    PerspectiveCamera  perspective{45, 0.5f, 30};
    OrthographicCamera ortho{-2 * kAspect, 2 * kAspect, 2, -2, 0.5f, 30};
    perspective.position_.Set(0, 0, 0);
    perspective.LookAt(0, 0, -1);
    ortho.position_.Set(0, 0, 0);
    ortho.LookAt(0, 0, -1);
    const Camera&      camera = orthographic ? static_cast<const Camera&>(ortho) : perspective;
    SceneView          view{scene, camera};
    renderer.SetClearColor({7.0f / 255, 12.0f / 255, 18.0f / 255, 1});

    // Give every depth plane the same on-screen stripe spacing. A blur error then cannot be
    // attributed to perspective shrinking its geometry before the effect.
    for (int plane = 0; plane < 3; ++plane) {
        const float distance   = 3.0f * (plane + 1);
        const float halfHeight =
            orthographic ? 2.0f : distance * std::tan(std::numbers::pi_v<float> / 8);
        const auto point = [&](int x, int y) -> Vec3 {
            return {
                (2.0f * x / kSize.width_ - 1) * halfHeight * kAspect,
                (1 - 2.0f * y / kSize.height_) * halfHeight,
                -distance};
        };
        std::vector<Vertex>        vertices;
        std::vector<std::uint32_t> indices;
        // Batch each plane into one mesh so the fixture isolates the fullscreen effect.
        for (int stripe = 0; stripe < 7; ++stripe) {
            const int  x     = 16 + plane * 80 + stripe * 10;
            const int  top   = 31 + (stripe % 2) * 13;
            const int  base  = 108 - plane * 6;
            const auto first = static_cast<std::uint32_t>(vertices.size());
            vertices.insert(
                vertices.end(),
                {{point(x, base), {}},
                 {point(x + 6, base), {}},
                 {point(x, top), {}},
                 {point(x + 6, top), {}}});
            indices.insert(
                indices.end(), {first, first + 1, first + 2, first + 2, first + 1, first + 3});
        }
        scene.Add(std::make_shared<Mesh>(
            std::make_shared<const Geometry>(std::move(vertices), std::move(indices)),
            MeshBasicMaterial{kColors[plane]}));
    }

    const auto sharp = renderer.RenderToImage(view, kSize);
    scene.SetPostEffects({PostEffect::Bokeh(6, 0.028f, 0.08f)});
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == sharp.pixels_,
        "Bokeh must wait for the next 3D paint when retained depth is absent");
    const auto image = renderer.RenderToImage(view, kSize);
    for (const int x : {16, 176}) {
        Expect(
            ReadPixel(image, x, 68) != ReadPixel(sharp, x, 68),
            "Near and far stripes should blur at their edges");
    }
    // The uncovered gaps are at the far clip plane, so only test pixels on the focused surface.
    for (int x = 126; x < 132; ++x) {
        Expect(
            ReadPixel(image, x, 68) == ReadPixel(sharp, x, 68),
            "Bokeh must keep the focal plane sharp");
    }
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == image.pixels_,
        "Compose-only must reuse the original scene depth");
    // Changing projection after UpdateView must not distort the previously stored depth.
    if (orthographic) {
        ortho = OrthographicCamera{-2 * kAspect, 2 * kAspect, 2, -2, 1, 18};
        ortho.position_.Set(0, 0, 0);
        ortho.LookAt(0, 0, -1);
    } else {
        perspective = PerspectiveCamera{45, 1, 18};
        perspective.position_.Set(0, 0, 0);
        perspective.LookAt(0, 0, -1);
    }
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == image.pixels_,
        "Recomposition must decode depth with the camera that painted it");

    view.SetPostEffects({PostEffect::Bokeh(3, 0.028f, 0.08f)});
    const auto refocused = renderer.ComposeToImage(view, kSize);
    Expect(
        ReadPixel(refocused, 16, 68) == ReadPixel(sharp, 16, 68) &&
            ReadPixel(refocused, 126, 68) != ReadPixel(sharp, 126, 68),
        "Changing focus without repainting must move the sharp plane");
    view.SetPostEffects({PostEffect::LUMINOSITY, PostEffect::Bokeh(3, 0.028f, 0.08f),
                         PostEffect::Bokeh(3, 0.028f, 0.08f)});
    // The planner keeps the scene draw and borrows the same two scratch slots across the stack.
    Detail::Compositor planner;
    const auto& plan = planner.Build(view, kSize, 1, {}, {}, true, {});
    Expect(
        plan.post_process_scratch_.size() == 2 &&
            std::ranges::count_if(plan.passes_, [](const auto& pass) {
                return std::holds_alternative<Detail::DrawPass>(pass);
            }) == 1,
        "Bokeh chains must reuse scratch images without a separate scene depth pass");
    const auto chained = renderer.ComposeToImage(view, kSize);
    const auto gray    = ReadPixel(chained, 16, 68);
    Expect(
        gray[0] == gray[1] && gray[1] == gray[2] && gray[0] > 0,
        "Bokeh must use the prior color effect while retaining the original scene depth");
    view.SetPostEffects({PostEffect::Bokeh(6, 0)});
    const auto& bypass = planner.Build(view, kSize, 1, {}, {}, true, {});
    Expect(
        bypass.post_process_scratch_.empty() &&
            std::ranges::none_of(bypass.targets_, &Detail::FrameTarget::sample_depth_),
        "Disabled Bokeh must not require a depth store or scratch attachment");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == sharp.pixels_,
        "Zero-aperture Bokeh must forward the original image");

    // Blur premultiplied coverage together with color so the layer can be composited over 2D.
    renderer.SetClearColor({0, 0, 0, 0});
    view.SetPostEffects({PostEffect::Bokeh(6, 0.028f, 0.08f)});
    const auto transparent = renderer.RenderToImage(view, kSize);
    const auto edge        = ReadPixel(transparent, 16, 68);
    Expect(
        edge[3] > 0 && edge[3] < 255 && edge[0] <= edge[3],
        "Bokeh must preserve premultiplied coverage at transparent edges");
    const Scene empty;
    SceneView   emptyView{empty, camera};
    emptyView.SetPostEffects({PostEffect::BOKEH});
    ExpectPixel(renderer.RenderToImage(emptyView, {9, 7}), 4, 3, {0, 0, 0, 0});
    std::cout << "Bokeh focus, retained depth, scratch reuse, and alpha passed\n";
    return image;
}

/**
 * @brief Validate the half-resolution Unreal Bloom pyramid against the matching WebGL fixture.
 * @param renderer Native device used for composition and readback.
 * @param wide Enables the wider profile with distinct per-level tints.
 * @return Tone-mapped reference image after the additive halo resolve.
 */
XOS::Nerion::Image TestUnrealBloom(XOS::Nerion::Isolated& renderer, bool wide) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{257, 145};
    constexpr OutputTransform kOutput{ToneMapping::REINHARD, 0.85f, true};
    Canvas2D canvas;
    canvas.FillRect({0, 0, 257, 145}, {0.025f, 0.038f, 0.055f, 1});
    // Separate the above-threshold sources spatially so fringes and scale weights can be
    // compared independently. The three right-hand swatches straddle the soft knee.
    canvas.FillRect({40, 48, 18, 16}, {3.0f, 1.1f, 0.23f, 1});
    canvas.FillRect({110, 81, 11, 22}, {0.32f, 1.42f, 4.2f, 1});
    canvas.FillRect({79, 35, 4, 4}, {4.0f, 2.0f, 1.7f, 1});
    canvas.FillRect({163, 45, 21, 18}, {0.84f, 0.84f, 0.84f, 1});
    canvas.FillRect({199, 73, 21, 18}, {0.855f, 0.855f, 0.855f, 1});
    canvas.FillRect({225, 103, 14, 16}, {0.91f, 0.91f, 0.91f, 1});
    CanvasView view{canvas};
    renderer.SetClearColor({0, 0, 0, 0});
    renderer.SetOutputTransform(kOutput);
    const auto baseline = renderer.RenderToImage(view, kSize);
    const auto effect   = wide
        ? PostEffect::UnrealBloom(
              {.strength_ = 0.85f,
               .radius_ = 1,
               .threshold_ = 0.85f,
               .tints_ = {Vec3{1, 0.65f, 0.9f}, Vec3{0.6f, 1, 0.9f}, Vec3{0.8f, 0.9f, 1},
                          Vec3{1, 0.55f, 0.35f}, Vec3{0.5f, 0.8f, 1}}})
        : PostEffect::UnrealBloom(0.85f, 0, 0.85f);
    view.SetPostEffects({effect});
    const auto image = renderer.ComposeToImage(view, kSize);
    Expect(
        ReadPixel(image, 62, 56)[0] >= ReadPixel(baseline, 62, 56)[0] + 12 &&
            ReadPixel(image, 122, 92)[2] >= ReadPixel(baseline, 122, 92)[2] + 12,
        "Unreal Bloom must produce visible HDR halos outside warm and cool sources");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == image.pixels_,
        "Repeated Unreal Bloom must reuse scratch without feeding back the previous halo");

    // A compositor plan proves that the first extraction image is reused as a blur target and
    // that a single resolve can sample all five live levels even when their extents coincide.
    Detail::Compositor planner;
    const auto& plan = planner.Build(view, kSize, 1, {}, kOutput, true, {});
    Expect(plan.post_process_scratch_.size() == 11, "Unexpected Unreal Bloom scratch target count");
    const auto& tiny = planner.Build(view, {1, 1}, 1, {}, kOutput, true, {});
    for (const auto& pass : tiny.passes_) {
        if (const auto* bloom = std::get_if<Detail::UnrealBloomCompositePass>(&pass)) {
            auto levels = bloom->levels_;
            std::ranges::sort(levels);
            Expect(
                std::adjacent_find(levels.begin(), levels.end()) == levels.end() &&
                    std::ranges::find(levels, bloom->target_) == levels.end(),
                "Collapsed Unreal Bloom levels must never alias another live input or destination");
        }
    }
    view.SetPostEffects({PostEffect::UnrealBloom(0)});
    const auto& bypass = planner.Build(view, kSize, 1, {}, kOutput, true, {});
    Expect(bypass.post_process_scratch_.empty(), "Inactive Unreal Bloom must skip its pyramid");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == baseline.pixels_,
        "Zero-strength Unreal Bloom must leave the image unchanged");

    view.SetPostEffects({});
    renderer.SetPostEffects({effect, PostEffect::OUTPUT});
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == image.pixels_,
        "Frame Unreal Bloom before Output must match a single opaque View stack");
    renderer.SetPostEffects({});

    // Halos outside an emissive shape contribute premultiplied coverage on a transparent layer.
    Canvas2D spark;
    spark.FillRect({15, 12, 5, 5}, {2.5f, 0.9f, 0.2f, 1});
    CanvasView transparent{spark};
    transparent.SetPostEffects({PostEffect::UnrealBloom(0.85f, 0.5f, 0.5f)});
    renderer.SetOutputTransform({.linear_hdr_ = true});
    const auto halo = ReadPixel(renderer.RenderToImage(transparent, {37, 31}), 21, 14);
    Expect(
        halo[3] > 0 && halo[3] < 255 && halo[0] <= halo[3],
        "Unreal Bloom must preserve halo coverage for transparent View composition");
    renderer.SetOutputTransform({});
    std::cout << "Unreal Bloom highlight threshold, pyramid reuse, tint, and alpha passed\n";
    return image;
}

/**
 * @brief Verify subpixel filtering, transparent edges, retained images, and frame scope.
 * @param renderer Native graphics device used for the RGB reference and alpha checks.
 * @return Antialiased three-triangle fixture matched by the Three.js capture.
 */
XOS::Nerion::Image TestSmaa(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{320, 240};
    renderer.SetClearColor({0, 0, 0, 0});

    // Use SMAA on a Canvas2D-only frame first, so a lookup upload never requires a 3D pipeline.
    Canvas2D canvas;
    canvas.FillRect({3, 3, 31, 21}, {0.25f, 0.75f, 0.4f, 1});
    CanvasView canvasView{canvas};
    canvasView.SetPostEffects({PostEffect::SMAA});
    ExpectPixel(renderer.RenderToImage(canvasView, {39, 31}), 12, 11, {64, 191, 102, 255});

    Scene scene;
    XOS::Nerion::test::PopulateFxaaScene(scene);
    PerspectiveCamera camera{48, 0.1f, 50};
    camera.position_.z_ = 5;
    SceneView view{scene, camera};
    const auto original = renderer.RenderToImage(view, kSize);
    view.SetPostEffects({PostEffect::SMAA});
    const auto softened = renderer.ComposeToImage(view, kSize);

    /*
     * The first temporary is dead by the time the last draw writes the
     * filtered color. Check both compatible formats and the disabled path.
     */
    Detail::Compositor planner;
    const auto& ldr = planner.Build(view, kSize, 1, {}, {}, true, {});
    Expect(ldr.post_process_scratch_.size() == 2, "SMAA retained a dead edge attachment");
    planner.Finish(false);
    view.SetPostEffects({PostEffect::Bloom(0.75f)});
    const auto& hdr = planner.Build(view, kSize, 1, {}, {.linear_hdr_ = true}, true, {});
    Expect(hdr.post_process_scratch_.size() == 2, "Bloom retained the first convolution image");
    planner.Finish(false);
    view.SetPostEffects({PostEffect::Bloom(0)});
    const auto& inactive = planner.Build(view, kSize, 1, {}, {}, true, {});
    Expect(inactive.post_process_scratch_.empty(), "Disabled Bloom allocated a destination");
    planner.Finish(false);
    view.SetPostEffects({PostEffect::SMAA});

    std::size_t changed = 0;
    // Antialias hundreds of boundary pixels while leaving the broad uniform faces unchanged.
    for (std::size_t pixel = 0; pixel < original.pixels_.size(); pixel += 4) {
        changed += !std::equal(
            original.pixels_.data() + pixel, original.pixels_.data() + pixel + 3,
            softened.pixels_.data() + pixel);
    }
    Expect(changed > 250 && changed < 2500, "SMAA did not stay confined to geometry boundaries");
    Expect(ReadPixel(softened, 0, 0) == ReadPixel(original, 0, 0), "SMAA changed a flat pixel");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == softened.pixels_,
        "A retained SMAA pass must not accumulate previous filtering");
    view.SetPostEffects({});
    renderer.SetPostEffects({PostEffect::SMAA, PostEffect::OUTPUT});
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == softened.pixels_,
        "Identical linear inputs must match between the per-View and frame SMAA stacks");
    renderer.SetPostEffects({});

    // Black has no RGB contrast against transparent black. Its coverage still needs smoothing.
    Scene transparent;
    const auto triangle = std::make_shared<const Geometry>(std::vector<Vertex>{
        {{-1.1f, -0.82f, 0}}, {{1.05f, -0.45f, 0}}, {{-0.32f, 1.05f, 0}}});
    transparent.Add(
        std::make_shared<Mesh>(triangle, MeshBasicMaterial{Color{0, 0, 0, 1}}));
    SceneView mask{transparent, camera};
    mask.SetPostEffects({PostEffect::SMAA});
    const auto coverage = renderer.RenderToImage(mask, {131, 113});
    unsigned    partial  = 0;
    for (std::size_t i = 0; i < coverage.pixels_.size(); i += 4) {
        Expect(
            coverage.pixels_[i] == 0 && coverage.pixels_[i + 1] == 0 &&
                coverage.pixels_[i + 2] == 0,
            "SMAA must preserve black RGB while modifying coverage");
        partial += coverage.pixels_[i + 3] > 0 && coverage.pixels_[i + 3] < 255;
    }
    Expect(partial > 40, "SMAA must filter coverage boundaries in a transparent View");
    std::cout << "SMAA edges, retained views, frame scope, and premultiplied coverage passed\n";
    return softened;
}

/**
 * @brief Exercise the raw, text, and image inputs for color grading on an actual device.
 * @param renderer Renderer that supplies retained images and the native lookup pipeline.
 * @return A six-row array of opaque colors matched by the Three.js LUTPass fixture.
 */
XOS::Nerion::Image TestColorLut(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const auto assets = std::filesystem::path{NXR_TEXTURE_FIXTURES};
    const auto cube = ColorLut::Load(assets / "color-grade.cube");
    const auto grid = ColorLut::Load(assets / "color-grade.3dl");
    Expect(cube->Size() == 4 && cube->IsHalfFloat() && grid->Size() == 4 && !grid->IsHalfFloat(),
           "Color LUT file layouts or storage types are incorrect");

    // Two strip orientations must yield the same red-fastest voxel order. Ignore incidental
    // alpha in the image and preserve the grading destination's original coverage instead.
    Image horizontal{{4, 2}, std::vector<std::uint8_t>(32)};
    Image vertical{{2, 4}, std::vector<std::uint8_t>(32)};
    for (unsigned b = 0; b < 2; ++b) {
        for (unsigned g = 0; g < 2; ++g) {
            for (unsigned r = 0; r < 2; ++r) {
                const std::array color{
                    static_cast<std::uint8_t>(255 - 180 * r),
                    static_cast<std::uint8_t>(25 + 120 * g),
                    static_cast<std::uint8_t>(20 + 170 * b),
                    std::uint8_t{17}};
                std::ranges::copy(color, horizontal.pixels_.begin() + (g * 4 + b * 2 + r) * 4);
                std::ranges::copy(color, vertical.pixels_.begin() + ((b * 2 + g) * 2 + r) * 4);
            }
        }
    }
    const auto strip = ColorLut::FromImageStrip(horizontal);
    Expect(std::ranges::equal(strip->Texels(), ColorLut::FromImageStrip(vertical)->Texels()),
           "Vertical and horizontal lookup strips disagree");
    const auto flipped = ColorLut::FromImageStrip(horizontal, true);
    Expect(flipped->Texels()[1] == std::byte{145} && strip->Texels()[1] == std::byte{25},
           "Color LUT did not apply the requested row flip");
    for (const std::string_view malformed : {"LUT_3D_SIZE 2\n0 0 0", "LUT_1D_SIZE 2\n0 0 0"}) {
        bool rejected = false;
        try {
            static_cast<void>(ColorLut::ParseCube(malformed));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Expect(rejected, "A truncated or one-dimensional .cube table must be rejected");
    }

    constexpr std::array kColors{
        Pixel{15, 32, 64, 255}, Pixel{226, 53, 33, 255}, Pixel{33, 191, 173, 255},
        Pixel{234, 222, 31, 255}, Pixel{119, 161, 217, 255}, Pixel{89, 75, 160, 255},
        Pixel{176, 110, 43, 255}, Pixel{255, 255, 255, 255}};
    constexpr int kHeight = 22;
    constexpr PixelSize kSize{224, kHeight * 6};
    Canvas2D swatches;
    for (std::size_t i = 0; i < kColors.size(); ++i) {
        const auto& rgb = kColors[i];
        swatches.FillRect(
            {static_cast<float>(28 * i), 0, 28, kHeight},
            {rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1});
    }
    ViewGroup group;
    for (int row = 0; row < 6; ++row) {
        group.Add(CanvasView{swatches}).SetBounds(
            {0, static_cast<float>(row * kHeight), kSize.width_, kHeight});
    }
    auto layers = group.Children();
    layers[1]->SetPostEffects({PostEffect::Lut(cube)});
    layers[2]->SetPostEffects({PostEffect::Lut(cube, 0.375f)});
    layers[3]->SetPostEffects({PostEffect::Lut(grid)});
    layers[4]->SetPostEffects({PostEffect::Lut(strip)});
    layers[5]->SetPostEffects({PostEffect::Lut(cube), PostEffect::Lut(strip, 0.625f)});
    renderer.SetClearColor({0, 0, 0, 0});
    const auto grading = renderer.RenderToImage(group, kSize);
    ExpectPixel(grading, 14, 11, kColors.front());
    Expect(ReadPixel(grading, 14, 11) != ReadPixel(grading, 14, 11 + kHeight),
           "A nonidentity color LUT did not change the original color");
    Expect(ReadPixel(grading, 42, 11 + kHeight) != ReadPixel(grading, 42, 11 + 2 * kHeight),
           "Color LUT intensity did not affect the interpolation");
    Expect(renderer.ComposeToImage(group, kSize).pixels_ == grading.pixels_,
           "Recomposition fed the prior grade back into a retained View");

    // Check the calibrated input range before tone mapping, including predivided transparency.
    const auto calibrated = ColorLut::ParseCube(
        "TITLE \"Calibrated # identity\"\r\nLUT_3D_SIZE 2\r\n"
        "DOMAIN_MIN 0.25 0 -0.5\nDOMAIN_MAX 0.75 2 0.5\n"
        "0 0 0 # first\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1");
    Canvas2D range;
    range.FillRect({0, 0, 8, 8}, {0.5f, 1.5f, 0.25f, 0.5f});
    range.FillRect({8, 0, 8, 8}, {1.2f, 2.6f, 0.75f, 1});
    CanvasView rangeView{range};
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.SetPostEffects({PostEffect::Lut(calibrated), PostEffect::OUTPUT});
    const auto normalized = renderer.RenderToImage(rangeView, {20, 8});
    ExpectPixel(normalized, 4, 4, {64, 96, 96, 128});
    ExpectPixel(normalized, 12, 4, {255, 255, 255, 255});
    ExpectPixel(normalized, 18, 4, {0, 0, 0, 0});
    renderer.SetPostEffects({});

    // A zero-strength pass must be an exact bypass even for an opaque out-of-domain input.
    const auto original = renderer.ComposeToImage(rangeView, {20, 8});
    rangeView.SetPostEffects({PostEffect::Lut(calibrated, 0)});
    Expect(renderer.ComposeToImage(rangeView, {20, 8}).pixels_ == original.pixels_,
           "Disabled color grading changed pixels");

    // Exercise HDR output samples too. Between these passes the red channel exceeds one.
    const std::array<Vec3, 8> doubled{{
        {0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {2, 2, 0},
        {0, 0, 2}, {2, 0, 2}, {0, 2, 2}, {2, 2, 2}}};
    const auto gain = ColorLut::FromSamples(2, doubled);
    const auto undo = ColorLut::FromSamples(2, doubled, {}, {4, 4, 4});
    Canvas2D bright;
    bright.FillRect({0, 0, 8, 8}, {0.75f, 0.25f, 0.5f, 1});
    CanvasView brightView{bright};
    brightView.SetPostEffects({PostEffect::Lut(gain), PostEffect::Lut(undo)});
    ExpectPixel(renderer.RenderToImage(brightView, {8, 8}), 4, 4, {191, 64, 128, 255});
    renderer.SetOutputTransform({});
    std::cout << "3D color LUT loaders, per-view reuse, trilinear HDR domain, and alpha passed\n";
    return grading;
}

/**
 * @brief Check TexturePass-style copying and blending in View and final frame stacks.
 * @param renderer Device used to exercise upload, sampling, composition and readback.
 * @return Four rows matching the original Three.js TexturePass reference.
 */
XOS::Nerion::Image TestTextureOverlay(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr int kWidth = 64;
    constexpr int kTile  = 24;
    constexpr PixelSize kSize{kWidth, 4 * kTile};
    const TextureSampling nearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_ = TextureSampling::Filter::NEAREST};
    // Distinct rows catch upside-down uploads. Red at zero alpha checks straight input coverage.
    const auto straight = std::make_shared<const Texture>(
        Image{{2, 2}, {240, 32, 16, 255, 0, 200, 160, 128, 240, 0, 0, 0, 224, 192, 32, 255}},
        TextureColorSpace::LINEAR, nearest);
    const auto premultiplied = std::make_shared<const Texture>(
        Image{{2, 2}, {240, 32, 16, 255, 0, 100, 80, 128, 0, 0, 0, 0, 224, 192, 32, 255}},
        TextureColorSpace::LINEAR, nearest);
    const auto blend = PostEffect::TextureOverlay(straight, 0.5f);
    Canvas2D stripes;
    stripes.FillRect({0, 0, 32, kTile}, {64 / 255.0f, 80 / 255.0f, 160 / 255.0f, 1});
    stripes.FillRect({32, 0, 32, kTile}, {32 / 255.0f, 112 / 255.0f, 96 / 255.0f, 1});
    ViewGroup group;
    for (int row = 0; row < 4; ++row) {
        group.Add(CanvasView{stripes}).SetBounds({0, float(row * kTile), kWidth, kTile});
    }
    const auto layers = group.Children();
    layers[1]->SetPostEffects({blend});
    layers[2]->SetPostEffects({PostEffect::TextureOverlay(premultiplied, 1, true)});
    layers[3]->SetPostEffects({
        blend, PostEffect::TextureOverlay(premultiplied, 0.25f, true),
        PostEffect::TextureOverlay(straight, 0)});
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 0});
    renderer.SetTransparentBackground(true);
    const auto image = renderer.RenderToImage(group, kSize);
    ExpectPixel(image, 16, 6, {64, 80, 160, 255});
    ExpectPixel(image, 16, kTile + 6, {152, 56, 88, 255});
    ExpectPixel(image, 48, kTile + 6, {24, 134, 112, 255});
    ExpectPixel(image, 16, kTile + 18, {64, 80, 160, 255});
    ExpectPixel(image, 48, 2 * kTile + 6, {0, 100, 80, 128});
    ExpectPixel(image, 16, 2 * kTile + 18, {0, 0, 0, 0});
    ExpectPixel(image, 16, 3 * kTile + 6, {174, 50, 70, 255});
    Expect(renderer.ComposeToImage(group, kSize).pixels_ == image.pixels_,
           "Texture overlay mutated the retained View during composition");

    auto baseView = CanvasView{stripes};
    renderer.SetPostEffects({blend});
    const auto frame = renderer.RenderToImage(baseView, {kWidth, kTile});
    ExpectPixel(frame, 16, 6, {152, 56, 88, 255});
    const auto srgb = std::make_shared<const Texture>(
        Image{{1, 1}, {128, 128, 128, 255}}, TextureColorSpace::SRGB);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.SetPostEffects({PostEffect::TextureOverlay(srgb), PostEffect::OUTPUT});
    ExpectPixel(renderer.RenderToImage(baseView, {kWidth, kTile}), 16, 6, {55, 55, 55, 255});
    renderer.SetOutputTransform({});

    // At 4× minification a nearest mip should average the checker, while a nearest base-level
    // lookup sees only one of its two colors.
    Image checker{{8, 8}, std::vector<std::uint8_t>(8 * 8 * 4)};
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const auto channel = static_cast<std::uint8_t>(((x + y) % 2) * 255);
            const auto pixel   = checker.pixels_.begin() + (y * 8 + x) * 4;
            std::ranges::copy(std::array{channel, channel, channel, std::uint8_t{255}}, pixel);
        }
    }
    auto mipSampling = nearest;
    mipSampling.mipmap_ = TextureSampling::Mipmap::NEAREST;
    const auto mip = std::make_shared<const Texture>(
        std::move(checker), TextureColorSpace::LINEAR, mipSampling);
    renderer.SetPostEffects({PostEffect::TextureOverlay(mip)});
    const auto minified = renderer.RenderToImage(baseView, {2, 2});
    ExpectPixel(minified, 0, 0, {128, 128, 128, 255});
    ExpectPixel(minified, 1, 1, {128, 128, 128, 255});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    std::cout << "Texture overlay orientation, filtering, mipmaps, alpha and View reuse passed\n";
    return image;
}

/**
 * @brief Verify camera-driven cube sampling and capture the original CubeTexturePass poses.
 * @param renderer Native device used for image readback.
 * @return Sheet of face orientations, seams, zoom, filtering and alpha controls.
 */
XOS::Nerion::Image TestCubeTexturePass(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{120, 80};
    constexpr int        kFaceSize = 16;
    std::array<Image, 6> faces;
    for (int face = 0; face < 6; ++face) {
        auto& image = faces[face];
        image.size_ = {kFaceSize, kFaceSize};
        // Unique face colors and independent horizontal and vertical gradients detect mirror
        // errors.
        for (int y = 0; y < kFaceSize; ++y) {
            for (int x = 0; x < kFaceSize; ++x) {
                const std::array pixel{
                    std::uint8_t(24 + face * 31 + x * 2),
                    std::uint8_t(32 + face * 7 + y * 11),
                    std::uint8_t(20 + face * 29 + (x + y) * 2),
                    std::uint8_t{255}};
                image.pixels_.insert(image.pixels_.end(), pixel.begin(), pixel.end());
            }
        }
    }
    const auto linear = CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR);
    const auto srgb   = CubeTexture::FromFaces(faces, TextureColorSpace::SRGB);
    const auto nearest =
        CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR, TextureSampling::Filter::NEAREST);
    for (auto& face : faces) {
        for (std::size_t pixel = 3; pixel < face.pixels_.size(); pixel += 4) {
            face.pixels_[pixel] = 128;
        }
    }
    const auto translucent = CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR);
    faces.back().size_.height_ -= 1;
    bool malformed = false;
    try {
        static_cast<void>(CubeTexture::FromFaces(faces));
    } catch (const std::invalid_argument&) {
        malformed = true;
    }
    Expect(malformed, "A mismatched cube face was accepted");
    // Exercise the six-file loader with both RGB and RGBA inputs in the same cube.
    std::array<std::filesystem::path, 6> files;
    for (std::size_t face = 0; face < files.size(); ++face) {
        files[face] = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (face % 2 == 0 ? "texture-rgba.png" : "texture-rgb.jpg");
    }
    const auto loaded = CubeTexture::Load(files);
    Expect(
        loaded->Atlas()->GetImage().size_ == PixelSize{12, 8},
        "The cubemap loader did not retain the faces and their gutters");

    constexpr Color  kClear{24.0f / 255, 48.0f / 255, 80.0f / 255, 1};
    const std::array aims{
        Vec3{    0,      0,     -1},
        Vec3{    1,  0.05f,   0.4f},
        Vec3{ 0.3f,      1,  0.14f},
        Vec3{-0.2f,     -1,  0.15f},
        Vec3{    1,  0.66f,      1},
        Vec3{    0,      0,      1},
        Vec3{0.15f, -0.03f,     -1},
        Vec3{   -1,  0.17f, -0.18f}
    };
    PerspectiveCamera camera{62, 0.1f, 100};
    camera.position_.Set(0, 0, 0);
    ViewGroup view;
    renderer.SetOutputTransform({});
    renderer.SetClearColor(kClear);
    renderer.SetTransparentBackground(false);
    Image sheet{
        {kSize.width_, int(aims.size()) * kSize.height_},
        {}
    };
    for (std::size_t frame = 0; frame < aims.size(); ++frame) {
        const auto aim = aims[frame];
        camera.LookAt(aim.x_, aim.y_, aim.z_);
        camera.SetZoom(frame == 5 ? 1.8f : 1.0f);
        const auto& cube = frame == 5   ? srgb
                           : frame == 6 ? nearest
                           : frame == 7 ? translucent
                                        : linear;
        renderer.SetPostEffects({PostEffect::CubeMap(camera, cube, frame == 7 ? 0.375f : 1)});
        const auto image = renderer.RenderToImage(view, kSize);
        if (frame == 0) {
            ExpectPixel(image, 60, 40, {194, 150, 195, 255}, 2);
        }
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }

    // A View stage borrows the live orientation while composition retains the original canvas.
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    Canvas2D   canvas;
    CanvasView sky{canvas};
    camera.LookAt(0, 0, -1);
    sky.SetPostEffects({PostEffect::CubeMap(camera, translucent, 0.375f)});
    const auto first = renderer.RenderToImage(sky, kSize);
    ExpectPixel(first, 60, 40, {37, 28, 37, 48}, 2);
    camera.position_.Set(3, 4, 5);
    camera.LookAt(3, 4, 4);
    Expect(
        renderer.ComposeToImage(sky, kSize).pixels_ == first.pixels_,
        "Translating an infinite cube moved its texture");
    camera.LookAt(4, 4, 5);
    Expect(
        renderer.ComposeToImage(sky, kSize).pixels_ != first.pixels_,
        "Rotating a retained cube layer did not update its view rays");
    sky.SetPostEffects({PostEffect::CubeMap(camera, linear, 0)});
    ExpectPixel(renderer.ComposeToImage(sky, kSize), 60, 40, {0, 0, 0, 0});
    // Frame output must tone-map the cube's linear colors when it appears before Output.
    camera.LookAt(3, 4, 4);
    renderer.SetOutputTransform({ToneMapping::REINHARD});
    renderer.SetPostEffects({PostEffect::CubeMap(camera, linear), PostEffect::OUTPUT});
    ExpectPixel(renderer.RenderToImage(view, kSize), 60, 40, {110, 94, 111, 255}, 2);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    std::cout << "CubeTexturePass faces, seams, live camera, color space and alpha passed\n";
    return sheet;
}

/**
 * @brief Compare scene pixelation, its two outline inputs, and independent normal rendering.
 * @param renderer Native device used to render into an offscreen SceneView.
 * @return Four images stacked top to bottom for comparison against Three.js.
 */
XOS::Nerion::Image TestRenderPixelated(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{126, 84};
    constexpr std::array kVariants{
        RenderPixelatedOptions{6,    0,    0},
        RenderPixelatedOptions{6,    0, 0.4f},
        RenderPixelatedOptions{6, 0.3f,    0},
        RenderPixelatedOptions{7, 0.3f, 0.4f}
    };
    Scene              scene;
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 20};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    SceneView view{scene, camera};
    // Preserve the pass's RGB against transparent composition when edges darken its alpha.
    renderer.SetTransparentBackground(true);
    scene.background_ = Color{22.0f / 255, 30.0f / 255, 38.0f / 255, 1};

    // Large depth steps and sloped faces give the two controls independent pixels to alter.
    const auto add = [&](const Vec3& size, const Vec3& point, const Vec3& angles, Color color) {
        auto mesh = std::make_shared<Mesh>(
            Geometry::Box(size.x_, size.y_, size.z_), MeshBasicMaterial{color});
        mesh->position_ = point;
        mesh->rotation_.Set(angles.x_, angles.y_, angles.z_);
        scene.Add(mesh);
    };
    add({3.8f, 2.55f, 0.28f}, {0.2f, -0.19f, -0.75f}, {}, {0.25f, 0.33f, 0.42f, 1});
    add({1.48f, 1.31f, 1.12f}, {-1.05f, 0.26f, 0.7f}, {0, -0.55f, 0}, {0.65f, 0.32f, 0.15f, 1});
    add({1.42f, 1.33f, 1.14f}, {0.95f, -0.17f, 0.95f}, {0.48f, 0, 0}, {0.18f, 0.56f, 0.34f, 1});

    Image sheet{
        {kSize.width_, kSize.height_ * int(kVariants.size())},
        {}
    };
    std::vector<Image> rows;
    for (const auto& pixelated : kVariants) {
        scene.SetRenderPixelated(pixelated);
        rows.push_back(renderer.RenderToImage(view, kSize));
        const auto& pixels = rows.back().pixels_;
        sheet.pixels_.insert(sheet.pixels_.end(), pixels.begin(), pixels.end());
    }
    // Each low-resolution sample must occupy a complete 6 by 6 block when both dimensions divide.
    for (int y = 0; y < kSize.height_; ++y) {
        for (int x = 0; x < kSize.width_; ++x) {
            Expect(
                ReadPixel(rows[0], x, y) == ReadPixel(rows[0], x - x % 6, y - y % 6),
                "Pixelation interpolated low-resolution samples");
        }
    }
    Expect(rows[0].pixels_ != rows[1].pixels_, "Depth edges did not modify pixelated beauty");
    Expect(rows[0].pixels_ != rows[2].pixels_, "Normal edges did not modify pixelated beauty");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == rows.back().pixels_,
        "Recomposing a retained pixelated View changed its output");

    // Bokeh must sample centered full-resolution depth after the low-resolution resolve.
    view.SetPostEffects({PostEffect::Bokeh(3.1f, 0.06f, 0.12f)});
    const auto defocused = renderer.RenderToImage(view, kSize);
    Expect(defocused.pixels_ != rows.back().pixels_, "Bokeh did not use the retained scene depth");
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == defocused.pixels_,
        "Recomposing lost the depth used by Bokeh");
    view.SetPostEffects({});

    // Resize across noninteger scale factors and past the one-texel lower bound.
    const auto resized = renderer.RenderToImage(view, {131, 89});
    Expect(resized.size_ == PixelSize{131, 89}, "Pixelated View kept the old destination size");
    const auto tiny = renderer.RenderToImage(view, {3, 5});
    Expect(ReadPixel(tiny, 0, 0) == ReadPixel(tiny, 2, 4), "Tiny View lost its one-texel resolve");

    // The View's explicit null overrides its scene default without affecting other Views.
    view.SetRenderPixelated(std::nullopt);
    Expect(
        renderer.RenderToImage(view, kSize).pixels_ != rows.back().pixels_,
        "An explicit View disable still inherited scene pixelation");

    // Independent normal material encodes the unlit front face in camera space.
    Scene      normalScene;
    SceneView  normalView{normalScene, camera};
    const auto normalMesh = std::make_shared<Mesh>(Geometry::Box(2, 2, 1), MeshNormalMaterial{});
    normalScene.Add(normalMesh);
    ExpectPixel(renderer.RenderToImage(normalView, kSize), 63, 42, {128, 128, 255, 255}, 1);
    MeshNormalMaterial mapped;
    mapped.normal_map_ = std::make_shared<Texture>(
        Image{
            {1, 1},
            {255, 128, 128, 255}
    },
        TextureColorSpace::LINEAR);
    mapped.normal_map_space_ = NormalMapSpace::OBJECT;
    mapped.opacity_          = 0.5f;
    normalMesh->material_    = mapped;
    ExpectPixel(renderer.RenderToImage(normalView, kSize), 63, 42, {128, 64, 64, 128}, 1);
    renderer.SetTransparentBackground(false);
    std::cout
        << "Pixelation, separate depth and normal edges, View reuse and normal material passed\n";
    return sheet;
}

/**
 * @brief Capture visible and occluded outlines and exercise their retained geometry masks.
 * @param renderer Native renderer used for offscreen scene painting and composition.
 * @return Three stacked results matching the stock Three.js OutlinePass fixture.
 */
XOS::Nerion::Image TestOutline(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{132, 88};
    Scene               scene;
    scene.background_ = Color{0.07f, 0.07f, 0.07f, 1};
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 20};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    SceneView view{scene, camera};

    const auto box = [](const Vec3& size, const Vec3& position, float gray) {
        auto mesh = std::make_shared<Mesh>(
            Geometry::Box(size.x_, size.y_, size.z_),
            MeshBasicMaterial{
                Color{gray, gray, gray, 1}
        });
        mesh->position_ = position;
        return mesh;
    };
    auto selection = std::make_shared<Group>();
    selection->Add(box({2.6f, 1.7f, 0.60f}, {-0.60f, 0.21f, 0.40f}, 0.25f));
    selection->Add(box({0.68f, 0.69f, 0.42f}, {1.65f, 0.65f, 0.65f}, 0.42f));
    scene.Add(selection);
    const auto occluder = box({1.21f, 2.77f, 0.55f}, {0.19f, 0.11f, 1.65f}, 0.17f);
    scene.Add(occluder);

    OutlineOptions style;
    style.selected_.emplace_back(selection);
    style.visible_edge_color_ = {0.12f, 0.80f, 0.35f, 1};
    style.hidden_edge_color_  = {0.85f, 0.18f, 0.10f, 1};
    scene.SetPostEffects({PostEffect::Outline(style)});
    const auto original = renderer.RenderToImage(view, kSize);
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ == original.pixels_,
        "Recomposition changed an accepted selection mask");

    // Neutral beauty makes visible and occluded edges independently detectable.
    unsigned visible = 0;
    unsigned hidden  = 0;
    for (int y = 0; y < kSize.height_; ++y) {
        for (int x = 0; x < kSize.width_; ++x) {
            const auto pixel = ReadPixel(original, x, y);
            visible += pixel[1] > pixel[0] + 14;
            hidden += pixel[0] > pixel[1] + 14;
        }
    }
    Expect(visible > 40 && hidden > 20, "Outline did not distinguish visible and occluded edges");

    // A different thickness and glow can reuse exactly the same scene and occlusion masks.
    style.edge_thickness_   = 2.25f;
    style.edge_glow_        = 0.60f;
    style.downsample_ratio_ = 3;
    scene.SetPostEffects({PostEffect::Outline(style)});
    const auto halo = renderer.ComposeToImage(view, kSize);
    Expect(halo.pixels_ != original.pixels_, "Reusing the mask ignored the new outline controls");

    // A repeated nearest pattern remains visible without drawing the blur stages.
    TextureSampling sample;
    sample.wrap_u_ = sample.wrap_v_ = TextureSampling::Wrap::REPEAT;
    sample.minification_ = sample.magnification_ = TextureSampling::Filter::NEAREST;
    style.pattern_                               = std::make_shared<Texture>(
        Image{
                                          {2, 2},
                                          {48, 48, 48, 255, 225, 225, 225, 255, 225, 225, 225, 255, 48, 48, 48, 255}
    },
        TextureColorSpace::LINEAR,
        sample);
    style.edge_strength_ = 0;
    scene.SetPostEffects({PostEffect::Outline(style)});
    const auto pattern = renderer.ComposeToImage(view, kSize);
    Expect(pattern.pixels_ != halo.pixels_, "Pattern-only mode did not reuse the geometry mask");

    // The chain must apply effects on either side in caller order.
    const auto black = PostEffect::Colorify(0, 0, 0);
    scene.SetPostEffects({PostEffect::Outline(style), black});
    const auto first = renderer.ComposeToImage(view, kSize);
    scene.SetPostEffects({black, PostEffect::Outline(style)});
    Expect(
        renderer.ComposeToImage(view, kSize).pixels_ != first.pixels_,
        "Outline ran outside the ordered effect stack");

    // Until the new selection is painted, the prior mask cannot be used for another object.
    style.selected_ = {occluder};
    scene.SetPostEffects({PostEffect::Outline(style)});
    const auto pending = renderer.ComposeToImage(view, kSize);
    Expect(pending.pixels_ != pattern.pixels_, "A new selection used an unrelated old mask");
    Expect(
        renderer.RenderToImage(view, kSize).pixels_ != pending.pixels_,
        "Updating a View did not publish its new selection");

    Image sheet{
        {kSize.width_, 3 * kSize.height_},
        {}
    };
    for (const auto* image : {&original, &halo, &pattern}) {
        sheet.pixels_.insert(sheet.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    std::cout
        << "Outline visible and hidden edges, mask retention, glow, pattern and order passed\n";
    return sheet;
}

/**
 * @brief Time an identical offscreen-heavy scene with and without conservative camera rejection.
 * @param renderer Native device used for the complete render and synchronous pixel readback.
 */
void BenchmarkFrustum(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{960, 540};
    constexpr unsigned  kOffscreen = 16000;
    constexpr unsigned  kVisible   = 192;
    constexpr unsigned  kFrames    = 24;
    Scene               scene;
    PerspectiveCamera   camera{48, 0.1f, 150};
    camera.position_.Set(0, 0, 18);
    camera.LookAt(0, 0, 0);
    SceneView                          view{scene, camera};
    const auto                         geometry = Geometry::Box(0.72f, 0.72f, 0.72f);
    std::vector<std::shared_ptr<Mesh>> offscreen;
    offscreen.reserve(kOffscreen);
    for (unsigned index = 0; index < kVisible + kOffscreen; ++index) {
        auto box = std::make_shared<Mesh>(
            geometry,
            MeshBasicMaterial{
                Color{0.22f, 0.40f, 0.66f, 1}
        });
        box->rotation_.Set(0.2f, 0.4f, 0.1f);
        if (index < kVisible) {
            box->position_.Set(float(index % 16) - 7.5f, float(index / 16) - 5.5f, 0);
        } else {
            box->position_.Set(
                48.0f + float(index % 128) * 0.75f,
                float(index % 32) * 0.4f - 6,
                float(index % 19) - 9);
            offscreen.push_back(box);
        }
        scene.Add(box);
    }

    const auto setCulling = [&](bool enabled) {
        for (const auto& box : offscreen) {
            box->frustum_culled_ = enabled;
        }
    };
    using Clock = std::chrono::steady_clock;
    std::array<std::array<double, kFrames>, 2> samples{};
    // Validate the exact output and warm native PSOs and buffer pools before sampling.
    setCulling(false);
    const auto baseline = renderer.RenderToImage(view, kSize);
    setCulling(true);
    const auto culled = renderer.RenderToImage(view, kSize);
    Expect(culled.pixels_ == baseline.pixels_, "Camera culling changed the visible workload");
    constexpr unsigned kBatch = 6;
    for (unsigned group = 0; group < kFrames / kBatch; ++group) {
        for (unsigned mode = 0; mode < samples.size(); ++mode) {
            setCulling(mode != 0);
            static_cast<void>(renderer.RenderToImage(view, kSize));
            for (unsigned index = 0; index < kBatch; ++index) {
                const auto start = Clock::now();
                const auto image = renderer.RenderToImage(view, kSize);
                samples[mode][group * kBatch + index] =
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                Expect(image.size_ == kSize, "Benchmark produced an unexpected physical target");
            }
        }
    }
    for (auto& mode : samples) {
        std::ranges::sort(mode);
    }
    constexpr unsigned kMedian = kFrames / 2;
    constexpr unsigned kP95    = (kFrames - 1) * 95 / 100;
    std::cout << "Camera culling " << kVisible << " visible + " << kOffscreen
              << " offscreen, 960x540 render + readback, " << kFrames
              << " samples/mode, exact RGBA\n";
    std::cout << "  off p50 " << samples[0][kMedian] << " ms, p95 " << samples[0][kP95] << " ms\n"
              << "  on  p50 " << samples[1][kMedian] << " ms, p95 " << samples[1][kP95] << " ms\n"
              << "  p50 speedup " << samples[0][kMedian] / samples[1][kMedian] << "x\n";
}

/**
 * @brief Time the diffuse gather with many small, spatially separated world-space blockers.
 * @param renderer Backend used for the fixed 640 by 420 render and synchronous readback.
 * @return Stable scene colors used to check before and after optimization.
 */
XOS::Nerion::Image BenchmarkIndirect(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{640, 420};
    constexpr unsigned  kFrames = 15;
    Scene               scene;
    const auto          camera = sample::ConfigureIndirectLight(scene);
    scene.shadows_enabled_     = false;
    // Place rigid geometry just outside the image in separated groups. Even off-camera
    // blockers remain in the visibility list of the world-space irradiance integral.
    const auto triangle = std::make_shared<Geometry>(
        std::vector<Vertex>{{{-0.3f, 0, 0}}, {{0.3f, 0, 0}}, {{0, 0.6f, 0}}});
    for (unsigned index = 0; index < 36; ++index) {
        auto blocker = std::make_shared<Mesh>(triangle);
        const float side = index < 18 ? -1.0f : 1.0f;
        blocker->position_.Set(side * (5.5f + float(index % 6) * 0.8f),
                               float(index % 3) * 0.3f, -4.0f + float(index / 6));
        scene.Add(blocker);
    }
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
    const SceneView view{scene, camera};
    const auto first = renderer.RenderToImage(view, kSize);
    for (unsigned warm = 0; warm < 4; ++warm) {
        static_cast<void>(renderer.RenderToImage(view, kSize));
    }
    std::array<double, kFrames> timings{};
    for (auto& sample : timings) {
        const auto start = std::chrono::steady_clock::now();
        const auto frame = renderer.RenderToImage(view, kSize);
        sample = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        Expect(frame.pixels_ == first.pixels_, "Diffuse benchmark produced unstable pixels");
    }
    std::ranges::sort(timings);
    std::cout << "Diffuse GI 640x420, " << kFrames << " frames, p50 " << timings[kFrames / 2]
              << " ms, p95 " << timings[(kFrames - 1) * 95 / 100] << " ms\n";
    return first;
}

/**
 * @brief Verify the print screen in both stack scopes and retain a comparison for every shape.
 * @param renderer Native device used for byte, HDR and transparent image checks.
 * @param flat Use uniform input and zero scatter for comparisons across unrelated GPU drivers.
 * @return Eight rows matching the Three.js HalftonePass image fixture.
 */
XOS::Nerion::Image TestHalftone(XOS::Nerion::Isolated& renderer, bool flat = false) {
    using namespace XOS::Nerion;
    using Shape = HalftoneOptions::Shape;
    using Blend = HalftoneOptions::Blend;
    // Share integer coordinates and byte color arithmetic with the browser fixture.
    constexpr PixelSize kTile{192, 64};
    Canvas2D input;
    if (flat) {
        input.FillRect({0, 0, kTile.width_, kTile.height_}, {96 / 255.0f, 160 / 255.0f, 200 / 255.0f, 1});
    } else {
        for (int band = 0; band < 4; ++band) {
            for (int column = 0; column < 12; ++column) {
                const Color ink{
                    ((column * 19 + band * 41 + 24) % 256) / 255.0f,
                    ((column * 47 + band * 17 + 63) % 256) / 255.0f,
                    ((column * 29 + band * 57 + 36) % 256) / 255.0f, 1};
                input.FillRect(
                    {static_cast<float>(column * 16), static_cast<float>(band * 16), 16, 16}, ink);
            }
        }
    }
    const std::array effects{
        std::vector<PostEffect>{},
        std::vector{PostEffect::Halftone()},
        std::vector{PostEffect::Halftone({
            .radius_ = 7.25f, .scatter_ = flat ? 0.0f : 0.55f, .blending_ = 0.65f,
            .shape_ = Shape::ELLIPSE, .blend_ = Blend::MULTIPLY})},
        std::vector{PostEffect::Halftone({
            .radius_ = 2.25f, .rotations_ = {}, .blending_ = 0.75f,
            .shape_ = Shape::LINE, .blend_ = Blend::ADD})},
        std::vector{PostEffect::Halftone({
            .radius_ = 5.5f, .blending_ = 0.5f, .shape_ = Shape::SQUARE,
            .blend_ = Blend::LIGHTER, .grayscale_ = true})},
        std::vector{PostEffect::Halftone({
            .radius_ = 10, .rotations_ = {-0.67f, 0.2f, -0.11f}, .blending_ = 0.85f,
            .shape_ = Shape::DIAMOND, .blend_ = Blend::DARKER})},
        std::vector{PostEffect::Halftone({.grayscale_ = true, .enabled_ = false})},
        std::vector{PostEffect::Halftone({.blending_ = 0, .grayscale_ = true})},
    };
    const PixelSize sheetSize{kTile.width_, kTile.height_ * static_cast<int>(effects.size())};
    ViewGroup atlas;
    // Each retained layer has independent controls but shares the sequential scratch target.
    for (std::size_t row = 0; row < effects.size(); ++row) {
        auto& layer = atlas.Add(CanvasView{input});
        layer.SetBounds({0, static_cast<float>(row * kTile.height_), kTile.width_, kTile.height_});
        layer.SetPostEffects(effects[row]);
    }
    renderer.SetClearColor({0, 0, 0, 0});
    const auto sheet = renderer.RenderToImage(atlas, sheetSize);
    const auto rowSize = static_cast<std::size_t>(4 * kTile.width_ * kTile.height_);
    const auto rowPixels = [&](std::size_t row) {
        return std::span{sheet.pixels_}.subspan(row * rowSize, rowSize);
    };
    Expect(std::ranges::equal(rowPixels(0), rowPixels(6)), "Disabled halftone changed the image");
    const uint8_t gray = flat ? 152 : 41;
    ExpectPixel(sheet, 0, 7 * kTile.height_, {gray, gray, gray, 255});
    for (std::size_t row = 1; row < 6; ++row) {
        Expect(!std::ranges::equal(rowPixels(0), rowPixels(row)), "Halftone shape did not render");
    }
    Expect(renderer.ComposeToImage(atlas, sheetSize).pixels_ == sheet.pixels_,
           "Recomposition changed a static halftone screen");

    // The frame stack uses the same plate coordinates and blending as an equal-size View.
    CanvasView fullFrame{input};
    // Both stages exercise the default four-pixel atlas. The second one can reuse its slot
    // as soon as the first resolve has consumed it.
    fullFrame.SetPostEffects({PostEffect::Halftone(), PostEffect::Halftone()});
    Detail::Compositor planner;
    const auto&        plan = planner.Build(fullFrame, kTile, 1, {}, {}, true, {});
    std::vector<unsigned> plateTargets;
    for (const auto& operation : plan.passes_) {
        if (const auto* plate = std::get_if<Detail::HalftoneAtlasPass>(&operation)) {
            plateTargets.push_back(plate->target_);
        }
    }
    Expect(plateTargets.size() == 2 && plateTargets[0] == plateTargets[1],
           "Two consecutive halftone passes must reuse their atlas attachment");
    fullFrame.SetPostEffects({});
    renderer.SetPostEffects({PostEffect::OUTPUT, PostEffect::Halftone()});
    Expect(std::ranges::equal(renderer.RenderToImage(fullFrame, kTile).pixels_, rowPixels(1)),
           "Halftone differs between equivalent View and frame inputs");
    renderer.SetPostEffects({});

    // Straight colors size the marks, while the original coverage controls composition.
    Canvas2D translucent;
    translucent.FillRect({8, 4, 176, 56}, {4.0f, 0.6f, 0.4f, 0.5f});
    CanvasView hud{translucent};
    renderer.SetOutputTransform({.linear_hdr_ = true});
    const auto bare = renderer.RenderToImage(hud, kTile);
    hud.SetPostEffects({PostEffect::Halftone()});
    const auto screened = renderer.ComposeToImage(hud, kTile);
    Expect(screened.pixels_ != bare.pixels_, "Halftone must change colors in a translucent View");
    // Check the full image, including pixels beyond the original rectangle and along its edges.
    for (std::size_t offset = 3; offset < bare.pixels_.size(); offset += 4) {
        Expect(screened.pixels_[offset] == bare.pixels_[offset], "Halftone changed View coverage");
    }
    Expect(ReadPixel(screened, 96, 32)[0] == 128,
           "Cached HDR intensity must saturate the mark before restoring its coverage");
    renderer.SetOutputTransform({});
    std::cout << "RGB halftone shapes, blends, atlas reuse, frame order and HDR coverage passed\n";
    return sheet;
}

/**
 * @brief Check that masked lights and alternative meshes contribute only to matching draw plans.
 */
void TestLodShadowPlans() {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(3, 0.2f, 3), MeshStandardMaterial{});
    floor->receive_shadow_ = true;
    floor->position_.y_ = -0.7f;
    scene.Add(floor);
    const auto lod = std::make_shared<LOD>();
    const auto near = std::make_shared<Mesh>(Geometry::Box(0.6f, 0.8f, 0.7f), MeshBasicMaterial{});
    const auto far = std::make_shared<Mesh>(Geometry::Box(0.9f, 0.8f, 0.7f), MeshBasicMaterial{});
    near->cast_shadow_ = far->cast_shadow_ = true;
    lod->AddLevel(near, 0).AddLevel(far, 5, 0.2f);
    scene.Add(lod);
    const auto light = std::make_shared<DirectionalLight>();
    light->position_.Set(0, 3, 3);
    light->cast_shadow_ = true;
    light->layers_.Set(3);
    scene.Add(light);
    PerspectiveCamera camera;
    camera.position_.z_ = 3.5f;
    SceneView view{scene, camera};
    Detail::Compositor planner;
    constexpr PixelSize kSize{96, 80};
    const auto drawPass = [](const Detail::Frame& frame) -> const Detail::DrawPass& {
        const auto found = std::ranges::find_if(frame.passes_, [](const auto& pass) {
            return std::holds_alternative<Detail::DrawPass>(pass);
        });
        Expect(found != frame.passes_.end(), "Expected a scene draw pass in the LOD plan");
        return std::get<Detail::DrawPass>(*found);
    };
    const auto& masked = planner.Build(view, kSize, 1, {});
    Expect(masked.draws_.size() == 2 && !drawPass(masked).shadows_,
           "A light on a masked layer still produced a shadow plan");
    planner.Finish(true);
    camera.layers_.Enable(3);
    camera.position_.z_ = 5.5f;
    const auto& outbound = planner.Build(view, kSize, 1, {});
    const auto& shadows = drawPass(outbound).shadows_;
    Expect(outbound.draws_.size() == 2 && shadows && shadows->casters_.size() == 1 &&
               outbound.draws_[shadows->casters_.front()].geometry_ ==
                   Geometry::Snapshot(far->GetGeometry()),
           "Only the selected detail mesh may appear in the shadow atlas");
    // Reject this plan, then return to a distance where the two histories would disagree.
    planner.Finish(false);
    camera.position_.z_ = 4.5f;
    const auto& inbound = planner.Build(view, kSize, 1, {});
    const auto& accepted = drawPass(inbound).shadows_;
    Expect(accepted && accepted->casters_.size() == 1 &&
               inbound.draws_[accepted->casters_.front()].geometry_ ==
                   Geometry::Snapshot(near->GetGeometry()),
           "A rejected paint advanced the committed LOD history");
    planner.Finish(true);
}

/**
 * @brief Compare LOD thresholds, masks, and zoom in a deterministic two-camera scene.
 * @param renderer Native backend recording the same poses as the Three.js fixture.
 * @return Vertically stacked color captures of nine camera states.
 */
XOS::Nerion::Image TestLodLayers(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    TestLodShadowPlans();
    constexpr PixelSize kTile{128, 96};
    constexpr Pixel kNear{215, 49, 32, 255};
    constexpr Pixel kMid{45, 116, 222, 255};
    constexpr Pixel kFar{219, 154, 58, 255};
    constexpr Pixel kMarker{51, 203, 120, 255};
    constexpr Pixel kBackground{13, 17, 29, 255};
    const auto color = [](const Pixel& bytes) {
        return Color{bytes[0] / 255.0f, bytes[1] / 255.0f, bytes[2] / 255.0f, 1};
    };
    const auto mesh = [&](float width, float height, const Pixel& rgba) {
        return std::make_shared<Mesh>(
            Geometry::Box(width, height, 0.125f), MeshBasicMaterial{color(rgba)});
    };
    const auto near = mesh(0.78f, 0.69f, kNear);
    const auto mid = mesh(1.02f, 0.74f, kMid);
    const auto far = mesh(1.27f, 0.58f, kFar);
    const auto marker = mesh(0.19f, 0.2f, kMarker);
    marker->position_.Set(0.8f, 0.53f, 0);
    marker->layers_.Set(31);
    const auto lod = std::make_shared<LOD>();
    lod->AddLevel(far, 9, 0.1f).AddLevel(near, 0).AddLevel(mid, -5, 0.2f);
    lod->Add(marker);
    Expect(lod->Levels().size() == 3 && lod->GetObjectForDistance(4.5) == near.get() &&
               lod->GetObjectForDistance(5) == mid.get() && lod->GetObjectForDistance(9) == far.get(),
           "LOD registration must sort thresholds and include the boundary");
    const auto parent = std::make_shared<Group>();
    parent->position_.Set(0.5f, 0, 2);
    parent->layers_.Set(7);
    parent->Add(lod);
    Scene scene;
    scene.background_ = color(kBackground);
    scene.Add(parent);
    OrthographicCamera cameraA{-1.25f, 1.25f, 0.9375f, -0.9375f};
    OrthographicCamera cameraB{-1.25f, 1.25f, 0.9375f, -0.9375f};
    cameraA.layers_.Enable(31);
    SceneView viewA{scene, cameraA};
    SceneView viewB{scene, cameraB};
    const auto placeCamera = [](Camera& camera, float distance, float zoom) {
        camera.position_.Set(0.5f, 0, 2 + distance);
        camera.LookAt(0.5f, 0, 2);
        camera.SetZoom(zoom);
    };
    Image sheet{{kTile.width_, 9 * kTile.height_}, {}};
    sheet.pixels_.reserve(4 * sheet.size_.width_ * sheet.size_.height_);
    const auto capture = [&](SceneView& view, Camera& camera, float distance, float zoom,
                             const Pixel& center, bool hasMarker) {
        placeCamera(camera, distance, zoom);
        const auto image = renderer.RenderToImage(view, kTile);
        ExpectPixel(image, 64, 48, center);
        // The marker remains under a masked parent and only its own layer determines inclusion.
        if (zoom == 1) {
            ExpectPixel(image, 104, 21, hasMarker ? kMarker : kBackground);
        }
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    capture(viewA, cameraA, 4.0f, 1, kMid, true);
    placeCamera(cameraA, 3.8f, 1);
    ExpectPixel(renderer.RenderToImage(viewA, kTile), 64, 48, kNear);
    capture(viewA, cameraA, 5.2f, 1, kMid, true);
    capture(viewA, cameraA, 4.5f, 1, kMid, true);
    parent->visible_ = false;
    ExpectPixel(renderer.RenderToImage(viewA, kTile), 64, 48, kBackground);
    parent->visible_ = true;
    ExpectPixel(renderer.RenderToImage(viewA, kTile), 64, 48, kMid);
    placeCamera(cameraA, 12, 1);
    ExpectPixel(renderer.ComposeToImage(viewA, kTile), 64, 48, kMid);
    // Start the other camera inside the near range, giving both implementations a known history.
    placeCamera(cameraB, 3.8f, 1);
    static_cast<void>(renderer.RenderToImage(viewB, kTile));
    capture(viewB, cameraB, 4.5f, 1, kNear, false);
    capture(viewB, cameraB, 9.5f, 1, kFar, false);
    capture(viewB, cameraB, 9.5f, 2, kNear, false);
    capture(viewA, cameraA, 3.8f, 1, kNear, true);
    lod->auto_update_ = false;
    placeCamera(cameraA, 10, 1);
    lod->Update(cameraA);
    Expect(lod->GetCurrentLevel() == 2, "Manual LOD update ignored the world origin or distance");
    capture(viewA, cameraA, 7.0f, 1, kFar, true);
    cameraA.layers_.Set(31);
    capture(viewA, cameraA, 7.0f, 1, kBackground, true);
    parent->visible_ = false;
    ExpectPixel(renderer.RenderToImage(viewA, kTile), 104, 21, kBackground);
    parent->visible_ = true;

    // A level detached through the base scene API must not remain in the alternative list.
    scene.Add(far);
    Expect(lod->Levels().size() == 2 && lod->GetCurrentLevel() == 0 &&
               lod->GetObjectForDistance(12) == mid.get(),
           "Reparenting an alternative left stale LOD membership");
    Expect(lod->RemoveLevel(5) && mid->Parent() == nullptr &&
               !lod->RemoveLevel(5) && lod->Levels().size() == 1,
           "Removing a detail level did not detach the selected child");
    // Optics zoom also applies to perspective cameras independently of LOD selection.
    PerspectiveCamera perspective;
    const auto unzoomed = perspective.Bounds(1.5f);
    perspective.SetZoom(2);
    Expect(perspective.Bounds(1.5f)[3] == unzoomed[3] * 0.5f, "Perspective zoom changed no optics");
    std::cout << "Scene LOD history, zoom, layers, shadow selection and reparenting passed\n";
    return sheet;
}

/**
 * @brief Capture point geometry, projection, point-local maps and depth against Three.js.
 * @param renderer Native renderer used to build the test view images.
 * @return Five vertically stacked stages of the fixture.
 */
XOS::Nerion::Image TestPoints(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 128};
    constexpr Pixel kBack{12, 20, 28, 255};
    const Color dark{12 / 255.0f, 20 / 255.0f, 28 / 255.0f, 1};
    const auto cloud = [](std::vector<PointVertex> vertices, const PointsMaterial& material) {
        return std::make_shared<Points>(
            std::make_shared<const Geometry>(std::move(vertices)), material);
    };
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetClearColor(dark);
    OrthographicCamera ortho;
    PerspectiveCamera perspective{90};
    Image sheet{{128, 640}, {}};
    const auto append = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };

    // The center behind an opaque mesh is covered while the other two points use vertex colors.
    Scene flat;
    PointsMaterial flatStyle;
    flatStyle.size_ = 12;
    flatStyle.vertex_colors_ = true;
    const auto colored = cloud({{{-0.625f, 0.5f, 0}, {0, 0.5f, 1, 1}},
                                {{0, 0.5f, 0}, {1, 0, 0, 1}},
                                {{0.625f, 0.5f, 0}, {0, 1, 0, 1}}}, flatStyle);
    flat.Add(colored);
    const auto occluder = std::make_shared<Mesh>(
        Geometry::Box(0.25f, 0.25f, 0.125f), MeshBasicMaterial{Color{0, 0, 1, 1}});
    occluder->position_.Set(-0.625f, 0.5f, 1);
    flat.Add(occluder);
    SceneView flatView{flat, ortho};
    const auto fixed = renderer.RenderToImage(flatView, kSize);
    ExpectPixel(fixed, 24, 32, {0, 0, 255, 255});
    ExpectPixel(fixed, 64, 32, {255, 0, 0, 255});
    ExpectPixel(fixed, 104, 32, {0, 255, 0, 255});
    ExpectPixel(fixed, 72, 32, kBack);
    append(fixed);
    // A device-pixel ratio of two doubles fixed-size logical points at the same target extent.
    const auto hidpi = renderer.RenderToImage(flatView, kSize, 2);
    ExpectPixel(hidpi, 72, 32, {255, 0, 0, 255});
    append(hidpi);

    // Color and green-channel coverage maps use top-down sprite coordinates.
    Scene mapped;
    const TextureSampling nearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_ = TextureSampling::Filter::NEAREST};
    PointsMaterial mappedStyle;
    mappedStyle.size_ = 40;
    mappedStyle.opacity_ = 0.5f;
    mappedStyle.alpha_test_ = 0.1f;
    mappedStyle.depth_write_ = false;
    mappedStyle.map_ = std::make_shared<const Texture>(
        Image{{2, 2}, {240, 64, 32, 255, 48, 224, 96, 255, 64, 112, 240, 255, 224, 192, 48, 255}},
        TextureColorSpace::LINEAR, nearest);
    mappedStyle.alpha_map_ = std::make_shared<const Texture>(
        Image{{2, 2}, {255, 255, 255, 255, 255, 0, 255, 255,
                       255, 64, 255, 255, 255, 255, 255, 255}},
        TextureColorSpace::LINEAR, nearest);
    mapped.Add(cloud({{{0, 0, 0}}}, mappedStyle));
    SceneView mappedView{mapped, ortho};
    const auto mappedImage = renderer.RenderToImage(mappedView, kSize);
    ExpectPixel(mappedImage, 54, 54, {126, 42, 30, 255});
    ExpectPixel(mappedImage, 74, 54, kBack);
    ExpectPixel(mappedImage, 54, 74, {19, 32, 55, 255});
    ExpectPixel(mappedImage, 74, 74, {118, 106, 38, 255});
    Expect(renderer.ComposeToImage(mappedView, kSize).pixels_ == mappedImage.pixels_,
           "A retained point View must recompose its previous pixels");
    append(mappedImage);

    // Perspective size is 32 pixels at eye depth four and 16 pixels at depth eight.
    Scene attenuated;
    PointsMaterial attenuatedStyle;
    attenuatedStyle.size_ = 2;
    attenuatedStyle.vertex_colors_ = true;
    attenuated.Add(cloud({{{-2, 0, 0}, {0.75f, 0.3f, 0, 1}},
                          {{4, 0, -4}, {0.25f, 0.75f, 1, 1}},
                          {{4.15f, 0.7f, 0}, {1, 1, 0, 1}},
                          {{0, 0, 3.95f}, {1, 0, 1, 1}}}, attenuatedStyle));
    SceneView perspectiveView{attenuated, perspective};
    const auto scaled = renderer.RenderToImage(perspectiveView, kSize);
    ExpectPixel(scaled, 18, 64, {191, 77, 0, 255});
    ExpectPixel(scaled, 105, 64, kBack);
    ExpectPixel(scaled, 98, 64, {64, 191, 255, 255});
    // Side clipping is applied to the disc's extent. Near clipping is applied to its eye depth.
    ExpectPixel(scaled, 126, 53, {255, 255, 0, 255});
    ExpectPixel(scaled, 64, 64, kBack);
    append(scaled);

    // Pixel-centered, single-pixel points take the native topology on all three APIs.
    Scene unit;
    PointsMaterial unitStyle;
    unitStyle.size_attenuation_ = false;
    unitStyle.vertex_colors_ = true;
    unit.Add(cloud({{{-0.4921875f, 0.4921875f, 0}, {1, 0, 0, 1}},
                    {{0.0078125f, -0.0078125f, 0}, {0, 1, 1, 1}}}, unitStyle));
    SceneView unitView{unit, ortho};
    const auto unitImage = renderer.RenderToImage(unitView, kSize);
    ExpectPixel(unitImage, 32, 32, {255, 0, 0, 255});
    ExpectPixel(unitImage, 64, 64, {0, 255, 255, 255});
    ExpectPixel(unitImage, 32, 33, kBack);
    append(unitImage);

    Scene overlaps;
    PointsMaterial overlapStyle;
    overlapStyle.size_ = 18;
    overlapStyle.opacity_ = 0.5f;
    overlapStyle.vertex_colors_ = true;
    const auto overlap = cloud({{{0, 0, 1}, {1, 0, 0, 1}}, {{0, 0, 0}, {0, 0, 1, 1}}}, overlapStyle);
    overlaps.Add(overlap);
    SceneView overlapView{overlaps, ortho};
    ExpectPixel(renderer.RenderToImage(overlapView, kSize), 64, 64, {134, 10, 14, 255});
    overlap->material_.depth_write_ = false;
    ExpectPixel(renderer.RenderToImage(overlapView, kSize), 64, 64, {67, 5, 135, 255});
    std::cout << "Point geometry, maps, occlusion, DPR and perspective size passed\n";
    return sheet;
}

/**
 * @brief Render the same imported points at authored size and as nine-pixel sprites.
 * @param renderer Native device used for both captures.
 * @param filename Fixture in glTF JSON or binary GLB form.
 * @return The authored rest pose and the enlarged pose at 0.75 seconds.
 */
std::array<XOS::Nerion::Image, 2> TestGltfPoints(XOS::Nerion::Isolated& renderer, std::string_view filename) {
    using namespace XOS::Nerion;
    const auto asset = ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / filename);
    const auto findPoints = [&](std::string_view name) -> Points& {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "The glTF point fixture lost a node");
        auto* cloud = dynamic_cast<Points*>(node->Children().front().get());
        Expect(cloud, "A glTF POINTS primitive did not become an NXR Points object");
        return *cloud;
    };
    auto& indexed = findPoints("Indexed");
    auto& shared  = findPoints("Shared");
    auto& opaque  = findPoints("Opaque");
    auto& blend   = findPoints("Blend");
    for (const auto* cloud : {&indexed, &shared, &opaque, &blend}) {
        Expect(cloud->material_.size_ == 1 && !cloud->material_.size_attenuation_,
               "glTF points must default to one pixel without distance attenuation");
    }
    const auto& geometry = indexed.GetGeometry();
    const auto  points   = geometry->PointVertices();
    const auto  uv       = geometry->PointUvs();
    Expect(geometry == shared.GetGeometry() && points.size() == 5 && uv.size() == 5,
           "Indexed point instances did not share the geometry and UVs");
    Expect(uv[0].y_ == 0.75f && uv[1].x_ == 0.625f && points[0].position_.x_ > 0 &&
               points[1].position_.x_ < 0 && points[4].color_.a_ < 0.2f,
           "The index expansion changed point order, coordinates or vertex color");
    const auto& mask = indexed.material_;
    Expect(mask.map_ && mask.vertex_colors_ && !mask.transparent_ && mask.depth_write_ &&
               mask.alpha_test_ == 0.5f && opaque.material_.depth_write_ &&
               !opaque.material_.transparent_ && !blend.material_.depth_write_ &&
               blend.material_.transparent_ && blend.GetGeometry()->PointVertices().size() == 3,
           "glTF point materials lost their color, cutoff or depth policy");

    constexpr PixelSize kSize{96, 72};
    constexpr Pixel     kBack{16, 24, 32, 255};
    Scene               scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-1.5f, 1.5f, 1.125f, -1.125f, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    auto rest = renderer.RenderToImage(view, kSize);
    ExpectPixel(rest, 16, 18, {204, 0, 0, 255});
    ExpectPixel(rest, 48, 18, {0, 0, 128, 255});
    ExpectPixel(rest, 64, 18, {204, 191, 0, 255});
    ExpectPixel(rest, 16, 6, {204, 0, 0, 255});
    ExpectPixel(rest, 16, 19, kBack);
    // Distinguish map-alpha clipping, unreferenced geometry and vertex-alpha clipping.
    ExpectPixel(rest, 32, 18, kBack);
    ExpectPixel(rest, 80, 18, kBack);
    ExpectPixel(rest, 88, 18, kBack);
    // All three sparse index values matter. The first two blend, while the farther one is occluded.
    ExpectPixel(rest, 22, 51, {128, 0, 128, 255});
    ExpectPixel(rest, 52, 51, {0, 128, 128, 255});
    ExpectPixel(rest, 72, 51, {255, 255, 0, 255});

    Expect(asset.animations_.size() == 1 && asset.animations_[0]->name_ == "PointTranslation",
           "The point cloud lost its translation animation");
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    mixer.SetTime(0.75);
    for (auto* cloud : {&indexed, &shared, &opaque, &blend}) {
        cloud->material_.size_ = 9;
    }
    auto animated = renderer.RenderToImage(view, kSize);
    ExpectPixel(animated, 16, 18, kBack);
    ExpectPixel(animated, 22, 18, {204, 0, 0, 255});
    // The full sprite must sample the authored UV even at a corner.
    ExpectPixel(animated, 18, 14, {204, 0, 0, 255});
    ExpectPixel(animated, 26, 22, {204, 0, 0, 255});
    ExpectPixel(animated, 27, 22, kBack);
    ExpectPixel(animated, 16, 6, {204, 0, 0, 255});
    return {std::move(rest), std::move(animated)};
}

/**
 * @brief Require identical images from embedded JSON and GLB buffer representations.
 * @param renderer Native renderer used for both forms.
 */
void TestGltfPointContainers(XOS::Nerion::Isolated& renderer) {
    const auto text   = TestGltfPoints(renderer, "gltf-points.gltf");
    const auto binary = TestGltfPoints(renderer, "gltf-points.glb");
    Expect(text[0].pixels_ == binary[0].pixels_ && text[1].pixels_ == binary[1].pixels_,
           "glTF JSON and GLB point clouds rendered different pixels");
    std::cout << "glTF and GLB indexed points, maps, coverage and node animation passed\n";
}

/**
 * @brief Capture a mixed point and triangle asset driven by one named morph clip.
 * @param renderer Native rendering device.
 * @param binary Read the GLB container instead of the equivalent embedded glTF file.
 * @return Rest, animated single-pixel, and animated nine-pixel frames.
 */
std::array<XOS::Nerion::Image, 3> TestGltfPointMorph(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-point-morph.glb" : "gltf-point-morph.gltf");
    const auto asset = ModelLoader{}.Load(path);
    const auto clouds = asset.MorphPoints();
    const auto meshes = asset.MorphMeshes();
    Expect(clouds.size() == 4 && meshes.size() == 2, "The mixed glTF lost a morph primitive");
    Expect(clouds[0]->GetGeometry() == clouds[2]->GetGeometry() &&
               clouds[1]->GetGeometry() == clouds[3]->GetGeometry() &&
               clouds[0]->GetGeometry()->MorphTargets()[0].positions_.size() == 5 &&
               clouds[0]->GetGeometry()->MorphTargets()[1].colors_.size() == 5,
           "Indexed point morph streams were not packed in draw order and shared");
    const auto& animated = clouds[0]->GetMorphWeights();
    const auto& second   = clouds[2]->GetMorphWeights();
    Expect(animated != second && animated == clouds[1]->GetMorphWeights() &&
               animated == meshes[0]->GetMorphWeights() && second == clouds[3]->GetMorphWeights() &&
               second == meshes[1]->GetMorphWeights() && animated->Values()[0] == 0.75f &&
               second->Values()[0] == 0.25f && clouds[0]->GetMorphTargetIndex("Rise") == 1,
           "A glTF node override or the per-node shared morph binding was lost");
    Expect(asset.animations_.size() == 1 && asset.animations_[0]->name_ == "PointMorph",
           "The shared point and triangle clip did not import");

    constexpr PixelSize kSize{96, 72};
    constexpr Pixel     kBack{16, 24, 32, 255};
    Scene               scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-1.5f, 1.5f, 1.125f, -1.125f, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    ExpectPixel(rest, 16, 18, {204, 0, 0, 255});
    ExpectPixel(rest, 64, 18, {204, 191, 0, 255});
    ExpectPixel(rest, 20, 6, {179, 0, 0, 255});

    mixer.SetTime(0.5);
    Expect(animated->Values()[0] == 0.5f && animated->Values()[1] == 0.5f &&
               second->Values()[0] == 0.25f && second->Values()[1] == 0,
           "The morph clip did not animate the instance independently");
    auto unit = renderer.RenderToImage(view, kSize);
    ExpectPixel(unit, 16, 18, kBack);
    ExpectPixel(unit, 24, 14, {153, 0, 0, 255});
    ExpectPixel(unit, 24, 15, kBack);
    ExpectPixel(unit, 48, 26, {0, 0, 64, 255});
    // At half weight the yellow point's morphed alpha falls below the material cutoff.
    ExpectPixel(unit, 60, 18, kBack);
    ExpectPixel(unit, 26, 55, {0, 191, 255, 255});
    ExpectPixel(unit, 48, 47, {191, 64, 0, 255});
    ExpectPixel(unit, 20, 6, {179, 0, 0, 255});
    ExpectPixel(unit, 86, 60, {64, 128, 191, 255});

    for (const auto& cloud : clouds) {
        cloud->material_.size_ = 9;
    }
    auto sprites = renderer.RenderToImage(view, kSize);
    ExpectPixel(sprites, 28, 18, {153, 0, 0, 255});
    ExpectPixel(sprites, 29, 18, kBack);
    ExpectPixel(sprites, 30, 59, {0, 191, 255, 255});
    ExpectPixel(sprites, 60, 18, kBack);
    Expect(asset.SetMorphWeight("Scatter", -0.25f) == 6 && animated->Values()[0] == -0.25f &&
               second->Values()[0] == -0.25f,
           "The named model edit missed a point or mesh primitive");
    return {std::move(rest), std::move(unit), std::move(sprites)};
}

/**
 * @brief Check that animation and shader variants match across both glTF containers.
 * @param renderer Native device used for both sets of captures.
 */
void TestGltfPointMorphContainers(XOS::Nerion::Isolated& renderer) {
    const auto text   = TestGltfPointMorph(renderer, false);
    const auto binary = TestGltfPointMorph(renderer, true);
    for (std::size_t i = 0; i < text.size(); ++i) {
        Expect(text[i].pixels_ == binary[i].pixels_, "glTF and GLB produced different point morphs");
    }
    // A color-only target uses no position slot. The completed RGBA value must be clamped
    // before multiplying by the material tint and applying its alpha test.
    using namespace XOS::Nerion;
    std::vector<PointVertex> vertices{{{0.03125f, -0.03125f, 0}, {0.75f, 0.5f, 0.5f, 0.25f}}};
    std::vector<MorphTarget> targets(1);
    targets[0].colors_ = {{1, -1, 0, 2}};
    auto cloud = std::make_shared<Points>(std::make_shared<const Geometry>(
        std::move(vertices), std::vector<Vec2>{}, std::move(targets)));
    cloud->SetMorphWeight(0, 1);
    cloud->material_.color_         = {0.25f, 1, 0.5f, 0.5f};
    cloud->material_.vertex_colors_ = true;
    cloud->material_.alpha_test_     = 0.75f;
    Scene scene;
    scene.Add(cloud);
    const OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 20};
    const SceneView view{scene, camera};
    ExpectPixel(renderer.RenderToImage(view, {32, 32}), 16, 16, {16, 24, 32, 255});
    cloud->material_.alpha_test_ = 0.25f;
    ExpectPixel(renderer.RenderToImage(view, {32, 32}), 16, 16, {64, 0, 64, 255});
    std::cout << "glTF and GLB point position and RGBA morphs passed\n";
}

/**
 * @brief Render strip and fan conversion with culling, alternate UVs and sparse deformation.
 * @param renderer Device used for color readback.
 * @param binary Select the GLB container for the same fixture.
 * @return Front rest, front animated, and rear animated views.
 */
std::array<XOS::Nerion::Image, 3> TestGltfTriangleModes(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-triangle-modes.glb" : "gltf-triangle-modes.gltf");
    const auto asset    = ModelLoader{}.Load(path);
    const auto geometry = [&](std::string_view name) -> const Geometry& {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "The glTF topology fixture lost a primitive");
        const auto* mesh = dynamic_cast<const Mesh*>(node->Children().front().get());
        Expect(mesh, "A strip or fan did not import as an indexed Mesh");
        return *mesh->GetGeometry();
    };
    const auto& implicitStrip = geometry("ImplicitStrip");
    const auto& sparseStrip   = geometry("SparseStrip");
    const auto& implicitFan   = geometry("ImplicitFan");
    const auto& skinnedFan    = geometry("SkinnedFan");
    Expect(
        std::ranges::equal(
            implicitStrip.Indices(),
            std::array<std::uint32_t, 12>{0, 1, 2, 3, 2, 1, 2, 3, 4, 5, 4, 3}) &&
            implicitStrip.Vertices().size() == 6 && implicitStrip.SecondaryUvs().size() == 6,
        "An implicit strip changed winding, attributes or vertex count");
    Expect(
        std::ranges::equal(
            sparseStrip.Indices(),
            std::array<std::uint32_t, 27>{3, 6, 1, 5, 1, 6, 1, 5, 5, 2, 5, 5, 5, 2,
                                          2, 2, 2, 2, 2, 2, 7, 4, 7, 2, 7, 4, 0}) &&
            sparseStrip.Vertices().size() == 8 && sparseStrip.Colors().size() == 8,
        "Sparse strip expansion lost a connector or changed the following triangle's parity");
    Expect(
        std::ranges::equal(
            implicitFan.Indices(),
            std::array<std::uint32_t, 15>{0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5, 0, 5, 6}) &&
            implicitFan.Vertices().size() == 7,
        "The implicit fan lost its anchor or allocated extra vertices");
    Expect(
        std::ranges::equal(
            skinnedFan.Indices(),
            std::array<std::uint32_t, 18>{5, 2, 6, 5, 6, 1, 5, 1, 4, 5, 4, 3, 5, 3, 0, 5, 0, 2}) &&
            skinnedFan.SkinVertices().size() == 7 && skinnedFan.MorphTargets().size() == 1 &&
            skinnedFan.MorphTargets()[0].positions_[4].y_ == 0.5f,
        "An indexed fan must retain the same vertex order for both deformation streams");
    const auto morphs = asset.MorphMeshes();
    Expect(
        morphs.size() == 1 && morphs[0]->skin_ && morphs[0]->GetMorphTargetIndex("Lift") == 0 &&
            asset.animations_.size() == 1 && asset.animations_[0]->name_ == "FanMotion",
        "The fan lost its skin or shared animation clip");

    constexpr PixelSize kSize{128, 96};
    constexpr Pixel     kBack{16, 24, 32, 255};
    Scene               scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    // Sample both halves of each strip plus a masked texel addressed through UV1.
    ExpectPixel(rest, 12, 12, {204, 0, 0, 255});
    ExpectPixel(rest, 12, 28, {0, 0, 255, 255});
    ExpectPixel(rest, 47, 12, kBack);
    ExpectPixel(rest, 47, 28, {204, 191, 0, 255});
    for (const auto sample : {
             std::array{ 68, 12},
             std::array{ 82, 27},
             std::array{ 99, 22},
             std::array{113, 36}
    }) {
        ExpectPixel(rest, sample[0], sample[1], {192, 102, 26, 255});
    }
    ExpectPixel(rest, 90, 22, kBack);
    ExpectPixel(rest, 22, 65, {64, 204, 89, 255});
    ExpectPixel(rest, 91, 69, {64, 115, 230, 255});
    ExpectPixel(rest, 99, 49, kBack);

    mixer.SetTime(0.5f);
    auto        posed = renderer.RenderToImage(view, kSize);
    const auto* joint = asset.scene_->GetObjectByName("FanJoint");
    Expect(
        joint && joint->position_.x_ == 0.125f && morphs[0]->GetMorphWeights()->Values()[0] == 0.5f,
        "The triangle fan's morph and joint channels did not both advance");
    ExpectPixel(posed, 99, 49, {64, 115, 230, 255});
    ExpectPixel(posed, 113, 36, {192, 102, 26, 255});

    // Every authored face uses one-sided materials. Looking back through the same scene
    // verifies that the native conversion preserves front-face orientation.
    camera.position_.z_ = -4;
    camera.LookAt(0, 0, 0);
    auto        back = renderer.RenderToImage(view, kSize);
    const Scene empty;
    const auto  clear = renderer.RenderToImage(SceneView{empty, camera}, kSize);
    Expect(back.pixels_ == clear.pixels_, "A strip or fan was visible from its culled back side");
    return {std::move(rest), std::move(posed), std::move(back)};
}

/**
 * @brief Require identical topology from both glTF containers and reject restart sentinels.
 * @param renderer Device tested with both containers.
 */
void TestGltfTriangleModeContainers(XOS::Nerion::Isolated& renderer) {
    const auto json = TestGltfTriangleModes(renderer, false);
    const auto glb  = TestGltfTriangleModes(renderer, true);
    for (std::size_t i = 0; i < json.size(); ++i) {
        Expect(json[i].pixels_ == glb[i].pixels_, "glTF and GLB converted different triangles");
    }
    bool rejected = false;
    try {
        const auto path =
            std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-triangle-restart.gltf";
        static_cast<void>(XOS::Nerion::ModelLoader{}.Load(path));
    } catch (const std::runtime_error& error) {
        rejected =
            std::string_view{error.what()}.find("reserved restart index") != std::string_view::npos;
    }
    Expect(rejected, "glTF accepted a uint8 restart value that also indexed a valid vertex");
    std::cout << "glTF and GLB strips, fans, winding, sparse indices and deformation passed\n";
}

/**
 * @brief Verify native line connectivity, alpha, depth and GPU position morph.
 * @param renderer Device accepting the imported line draws.
 * @param binary Whether to use the fixture's GLB container.
 * @return Original and morphed line scenes.
 */
std::array<XOS::Nerion::Image, 2> TestGltfLines(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-lines.glb" : "gltf-lines.gltf");
    const auto asset = ModelLoader{}.Load(path);
    const auto findLine = [&](std::string_view name) -> const Line& {
        const auto* node = asset.scene_->GetObjectByName(name);
        Expect(node && node->Children().size() == 1, "A glTF line node was not instantiated");
        const auto* line = dynamic_cast<const Line*>(node->Children().front().get());
        Expect(line, "A glTF line was not instantiated as an NXR Line");
        return *line;
    };
    const auto& segments = findLine("Segments");
    const auto& strip    = findLine("Stroke");
    const auto& loop     = findLine("Loop");
    Expect(segments.GetGeometry()->Topology() == PrimitiveTopology::LINE_SEGMENTS &&
               segments.GetGeometry()->Indices().empty() && segments.depth_write_ &&
               segments.GetGeometry()->SecondaryUvs().size() == 6 && segments.material_.map_,
           "Independent glTF segments lost their implicit order or authored UVs");
    Expect(strip.GetGeometry()->Topology() == PrimitiveTopology::LINE_STRIP &&
               std::ranges::equal(strip.GetGeometry()->Indices(),
                                  std::array<std::uint32_t, 4>{2, 0, 3, 1}) &&
               strip.material_.transparent_ && !strip.depth_write_,
           "The sparse strip lost element order or its blend depth policy");
    Expect(loop.GetGeometry()->Topology() == PrimitiveTopology::LINE_LOOP &&
               std::ranges::equal(loop.GetGeometry()->Indices(),
                                  std::array<std::uint32_t, 5>{0, 1, 2, 3, 0}),
           "The line loop lost its closing segment");
    Expect(asset.MorphLines().size() == 1 && strip.GetMorphTargetIndex("Lower") == 0 &&
               asset.animations_.size() == 1 && asset.animations_[0]->name_ == "LineMorph",
           "The glTF line lost its morph target or animation clip");

    constexpr PixelSize kSize{96, 72};
    constexpr Pixel kBack{16, 24, 32, 255};
    constexpr Pixel kBlend{8, 114, 144, 255};
    Scene scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-1.5f, 1.5f, 1.125f, -1.125f, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    ExpectPixel(rest, 16, 10, {255, 0, 0, 255});
    ExpectPixel(rest, 16, 11, kBack);
    ExpectPixel(rest, 70, 10, kBack);
    ExpectPixel(rest, 21, 23, {0, 0, 255, 255});
    ExpectPixel(rest, 70, 23, {255, 255, 0, 255});
    ExpectPixel(rest, 20, 46, kBlend);
    ExpectPixel(rest, 42, 46, {56, 56, 56, 255});
    ExpectPixel(rest, 64, 46, {255, 166, 32, 255});
    ExpectPixel(rest, 72, 46, kBack);
    ExpectPixel(rest, 31, 56, kBlend);

    mixer.SetTime(0.5);
    auto posed = renderer.RenderToImage(view, kSize);
    ExpectPixel(posed, 31, 56, kBack);
    ExpectPixel(posed, 31, 60, kBlend);
    ExpectPixel(posed, 42, 46, {56, 56, 56, 255});
    Expect(asset.SetMorphWeight("Lower", -0.25f) == 1 &&
               strip.GetMorphWeights()->Values()[0] == -0.25f,
           "The named model API missed the line morph influence");
    return {std::move(rest), std::move(posed)};
}

/**
 * @brief Require equal material and raster output from JSON and binary model containers.
 * @param renderer Device used for both captures.
 */
void TestGltfLineContainers(XOS::Nerion::Isolated& renderer) {
    const auto text   = TestGltfLines(renderer, false);
    const auto binary = TestGltfLines(renderer, true);
    Expect(text[0].pixels_ == binary[0].pixels_ && text[1].pixels_ == binary[1].pixels_,
           "glTF JSON and GLB lines drew different pixels");
    std::cout << "glTF and GLB segments, strips, loops, depth, coverage and line morphs passed\n";
}

/**
 * @brief Exercise imported directional, point, and spot lights in a moving node hierarchy.
 * @param renderer Backend used to render the receiver at the two clip positions.
 * @param binary Whether to load the GLB container.
 * @return Captures at the start and three quarters of a second into the clip.
 */
std::array<XOS::Nerion::Image, 2> TestGltfPunctualLights(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-punctual.glb" : "gltf-punctual.gltf");
    const auto asset = ModelLoader{}.Load(path);
    // Compare the three emitter types and the two mounts sharing the same source definition.
    const auto* key =
        dynamic_cast<const DirectionalLight*>(asset.scene_->GetObjectByName("RedKey"));
    const auto* upper = asset.scene_->GetObjectByName("PointUpper");
    const auto* lower = asset.scene_->GetObjectByName("PointLower");
    const auto* spot  = dynamic_cast<const SpotLight*>(asset.scene_->GetObjectByName("GreenSpot"));
    Expect(
        key && key->Parent()->name_ == "KeyMount" && key->target_.z_ == -1 && key->color_.r_ == 1 &&
            key->intensity_ == 0.8f && !key->cast_shadow_,
        "glTF lost the directional light's attachment, aim, or illuminance");
    Expect(
        upper && lower && upper->Children().size() == 1 && lower->Children().size() == 1,
        "A glTF point light attachment was lost");
    const auto* upperPoint = dynamic_cast<const PointLight*>(upper->Children().front().get());
    const auto* lowerPoint = dynamic_cast<const PointLight*>(lower->Children().front().get());
    Expect(
        upperPoint && lowerPoint && upperPoint != lowerPoint && upperPoint->distance_ == 1.2f &&
            lowerPoint->intensity_ == 1.4f && lowerPoint->color_.b_ == 1,
        "Shared glTF point light data did not create two independent emitters");
    Expect(
        spot && spot->target_.z_ == -1 && spot->distance_ == 1.8f && spot->angle_ == 0.45f &&
            std::abs(spot->angle_ * (1 - spot->penumbra_) - 0.17f) < 1e-6f &&
            asset.animations_.size() == 1 && asset.animations_[0]->name_ == "SpotSweep",
        "glTF lost the spot cone or its ancestor animation");

    constexpr PixelSize kSize{96, 72};
    Scene               scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-1.5f, 1.5f, 1.125f, -1.125f, 0.1f, 20};
    const SceneView    view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});

    // Advance the mount far enough to separate the two cones at their center pixels.
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_[0]).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    mixer.SetTime(0.75);
    auto posed = renderer.RenderToImage(view, kSize);

    // Use separate light colors so a missing source, incorrect cutoff, or bad pose is visible.
    Expect(
        ReadPixel(rest, 48, 36)[0] > 35 && ReadPixel(rest, 66, 19)[2] > 180 &&
            ReadPixel(rest, 75, 53)[2] > 160 && ReadPixel(rest, 15, 36)[2] == 0,
        "Imported glTF directional and point lights did not illuminate the expected regions");
    Expect(
        ReadPixel(rest, 16, 36)[1] > 110 && ReadPixel(posed, 16, 36)[1] < 20 &&
            ReadPixel(posed, 35, 36)[1] > 110 && ReadPixel(rest, 35, 36)[1] < 20,
        "The imported spotlight cone failed to follow its animated parent");
    return {std::move(rest), std::move(posed)};
}

/**
 * @brief Require JSON and binary glTF to preserve the same lights and animated image.
 * @param renderer Device used for both model containers.
 */
void TestGltfPunctualLightContainers(XOS::Nerion::Isolated& renderer) {
    const auto text   = TestGltfPunctualLights(renderer, false);
    const auto binary = TestGltfPunctualLights(renderer, true);
    Expect(
        text[0].pixels_ == binary[0].pixels_ && text[1].pixels_ == binary[1].pixels_,
        "glTF JSON and GLB lights rendered different pixels");
}

/**
 * @brief Verify imported lenses, authored transforms, animation and an open far plane.
 * @param renderer Backend used to capture the four camera poses.
 * @param binary Whether to load the same fixture as GLB.
 * @return Finite perspective at rest and in motion, orthographic, and open perspective.
 */
std::array<XOS::Nerion::Image, 4> TestGltfCameras(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
                      (binary ? "gltf-cameras.glb" : "gltf-cameras.gltf");
    const auto asset = ModelLoader{}.Load(path);
    Expect(
        asset.cameras_.size() == 5 && asset.animations_.size() == 1,
        "glTF did not retain four camera definitions and their additional instance");
    const auto* wide  = dynamic_cast<const PerspectiveCamera*>(asset.cameras_[0].get());
    const auto* ortho = dynamic_cast<const OrthographicCamera*>(asset.cameras_[1].get());
    const auto* open  = dynamic_cast<const PerspectiveCamera*>(asset.cameras_[2].get());
    Expect(
        wide && wide->name_ == "CameraWide" && wide->AspectRatio() == 4 / 3.0f &&
            wide->Bounds(1) == wide->Bounds(2) && wide->FarPlane() == 9,
        "glTF finite camera lost its fixed aspect or far plane");
    Expect(
        ortho && ortho->name_ == "CameraOrtho" && ortho->NearPlane() == 0 &&
            ortho->Bounds(2) == std::array{-1.55f, 1.55f, -1.1625f, 1.1625f},
        "glTF orthographic camera lost its authored magnification");
    Expect(
        open && !open->AspectRatio() && std::isinf(open->FarPlane()) &&
            open->Bounds(2)[1] == 2 * open->Bounds(1)[1] && asset.cameras_[3]->name_ == "Spare" &&
            !asset.cameras_[3]->Mount(),
        "glTF open and detached cameras lost their default optics");

    // Shared source lenses attach to separate live nodes. Their positions include parent scale.
    const auto restPose = wide->Pose();
    const auto altPose  = asset.cameras_[4]->Pose();
    Expect(
        wide->Mount() && wide->Mount()->name_ == "TrackingView" &&
            asset.cameras_[4].get() != wide && asset.cameras_[4]->Mount() &&
            asset.cameras_[4]->Mount()->name_ == "AlternateView" &&
            std::abs(restPose.eye_.x_ - 0.18f) < 1e-6f && restPose.eye_.z_ == 4 &&
            altPose.eye_.x_ == -0.58f && std::abs(restPose.forward_.z_ + 1) < 1e-6f,
        "A glTF camera did not separate its scaled position from its rigid orientation");

    constexpr PixelSize kWideSize{96, 72};
    constexpr PixelSize kSquareSize{96, 96};
    Scene               scene;
    scene.Add(asset.scene_);
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_.front()).Play();
    auto rest = renderer.RenderToImage(SceneView{scene, *wide}, kWideSize);
    mixer.SetTime(0.75);
    auto       posed    = renderer.RenderToImage(SceneView{scene, *wide}, kWideSize);
    auto       parallel = renderer.RenderToImage(SceneView{scene, *ortho}, kWideSize);
    auto       infinite = renderer.RenderToImage(SceneView{scene, *open}, kSquareSize);
    const auto moved    = wide->Pose();
    Expect(
        rest.pixels_ != posed.pixels_ && rest.pixels_ != parallel.pixels_ &&
            moved.eye_.x_ > 0.55f && moved.up_.x_ < -0.3f,
        "A moving glTF mount did not translate and roll the resulting picture");

    // An open frustum must draw beyond the finite stock-loader fallback distance.
    Scene depthScene;
    auto  distant = std::make_shared<Mesh>(
        Geometry::Plane(750'000, 750'000),
        MeshBasicMaterial{
            Color{0, 1, 0, 1}
    });
    distant->position_.z_ = -3'000'000;
    depthScene.Add(std::move(distant));
    const PerspectiveCamera limited{open->Fov(), open->NearPlane(), 2'000'000};
    ExpectPixel(
        renderer.RenderToImage(SceneView{depthScene, *open}, kSquareSize),
        48,
        48,
        {0, 255, 0, 255});
    ExpectPixel(
        renderer.RenderToImage(SceneView{depthScene, limited}, kSquareSize),
        48,
        48,
        {16, 24, 32, 255});
    return {std::move(rest), std::move(posed), std::move(parallel), std::move(infinite)};
}

/**
 * @brief Require JSON and binary containers to produce identical camera poses and color.
 * @param renderer Device used for both asset loads.
 */
void TestGltfCameraContainers(XOS::Nerion::Isolated& renderer) {
    const auto text   = TestGltfCameras(renderer, false);
    const auto binary = TestGltfCameras(renderer, true);
    for (std::size_t index = 0; index < text.size(); ++index) {
        Expect(
            text[index].pixels_ == binary[index].pixels_,
            "glTF JSON and GLB cameras rendered different pixels");
    }
}

/**
 * @brief Compare each stitched camera with its full frustum and capture the two results for r187.
 * @param renderer Native backend rendering independent tiles through a shared View tree.
 * @return Perspective and orthographic grids packed as two vertical rows.
 */
XOS::Nerion::Image TestCameraViewOffset(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{112, 144};
    // Unequal tiles check both offsets and dimensions, including initial perspective aspect.
    constexpr std::array<std::array<int, 4>, 4> kTiles{{
        {0, 0, 63, 57}, {63, 0, 49, 57}, {0, 57, 63, 87}, {63, 57, 49, 87}}};
    Scene scene;
    const auto add = [&](float width, float height, Vec3 position, Color color) {
        auto plate = std::make_shared<Mesh>(Geometry::Plane(width, height), MeshBasicMaterial{color});
        plate->position_ = position;
        scene.Add(std::move(plate));
    };
    // Overlap the plates at different depths and place their edges on both sides of the seams.
    add(1.45f, 1.96f, {-0.82f, 0.65f, 0.35f}, {0.92f, 0.23f, 0.14f, 1});
    add(1.82f, 1.32f, {0.63f, 0.58f, 0.19f}, {0.12f, 0.72f, 0.36f, 1});
    add(0.89f, 1.84f, {0.01f, -0.61f, 0.72f}, {0.88f, 0.67f, 0.18f, 1});
    add(2.76f, 0.57f, {-0.17f, -1.13f, -0.48f}, {0.22f, 0.44f, 0.83f, 1});
    add(2.16f, 1.73f, {0.17f, 0.23f, -0.92f}, {0.49f, 0.29f, 0.76f, 1});
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    const auto capture = [&](auto camera) {
        camera.position_.Set(0.2f, 0.12f, 4.5f);
        camera.LookAt(0, 0, 0);
        camera.SetZoom(1.15f);
        const auto full = renderer.RenderToImage(SceneView{scene, camera}, kSize);
        std::array cameras{camera, camera, camera, camera};
        ViewGroup  group;
        for (std::size_t index = 0; index < cameras.size(); ++index) {
            const auto [x, y, width, height] = kTiles[index];
            auto& tile = cameras[index];
            tile.SetViewOffset(kSize.width_, kSize.height_, x, y, width, height);
            group.Add(SceneView{scene, tile}).SetBounds({
                float(x), float(y), float(width), float(height)});
        }
        auto stitched = renderer.RenderToImage(group, kSize);
        Expect(stitched.pixels_ == full.pixels_, "Tiled camera did not reproduce its full image");
        cameras.front().ClearViewOffset();
        Expect(
            renderer.RenderToImage(SceneView{scene, cameras.front()}, kSize).pixels_ == full.pixels_,
            "Clearing the first tile did not restore the full camera projection");
        return stitched;
    };
    PerspectiveCamera perspective{55, 0.1f, 12};
    perspective.SetFilmGauge(32);
    perspective.SetFilmOffset(2.5f);
    // A camera following its View can resolve the film gate before it draws its first frame.
    Expect(perspective.FilmWidth(2) == 32 && perspective.FilmHeight(2) == 16,
           "The landscape film gate did not follow the View aspect");
    // A cleared perspective crop keeps the full-image aspect, as in Three.js.
    perspective.SetViewOffset(112, 144, 0, 0, 112, 144);
    perspective.ClearViewOffset();
    Expect(perspective.AspectRatio() == 112.0f / 144.0f, "View offset lost the full-image aspect");
    const auto close = [](float actual, float expected) {
        return std::abs(actual - expected) < 2e-5f;
    };
    // These numbers come from the stock r187 PerspectiveCamera with the same lens and tile.
    Expect(close(perspective.FilmWidth(2), 24.888889f) && perspective.FilmHeight(2) == 32 &&
           close(perspective.FocalLength(), 30.735714f),
           "The portrait film gate or derived focal length diverged from r187");
    perspective.SetFocalLength(28);
    auto lens = perspective;
    lens.SetZoom(1.15f);
    lens.SetViewOffset(112, 144, 63, 57, 49, 87);
    Expect(close(lens.Fov(), 59.489763f) && close(lens.EffectiveFov(), 52.845049f) &&
           close(lens.FocalLength(), 28), "Focal length, FOV and zoom must remain distinct");
    const auto section = lens.ViewBounds(3.25f);
    const auto extent  = lens.ViewSize(3.25f);
    Expect(close(section[0], 0.483456f) && close(section[1], 1.582490f) &&
           close(section[2], -1.614907f) && close(section[3], 0.336439f) &&
           close(extent.x_, 1.099034f) && close(extent.y_, 1.951346f),
           "Focal length, zoom, shift and tile returned the wrong view rectangle");
    bool invalidLens = false;
    try {
        lens.SetFocalLength(0);
    } catch (const std::invalid_argument&) {
        invalidLens = true;
    }
    Expect(invalidLens && lens.ViewBounds(3.25f) == section, "Invalid focal length changed the projection");
    auto       atlas             = capture(perspective);
    const auto orthographicFrame = capture(OrthographicCamera{-2.25f, 1.6f, 2.7f, -2.3f, 0.1f, 12});

    // Overscan and subpixel camera motion can both use a signed fractional tile origin.
    OrthographicCamera overscan{-2, 2, 1, -1};
    overscan.SetViewOffset(80, 40, -10.5, 5.5, 20, 10);
    const auto bounds = overscan.Bounds(1);
    Expect(bounds == std::array{-2.525f, -1.525f, 0.225f, 0.725f},
           "Fractional overscan did not use top-left image coordinates");
    bool rejected = false;
    try {
        overscan.SetViewOffset(80, 40, 0, 0, 0, 10);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected && overscan.Bounds(1) == bounds, "An invalid tile changed the camera");

    atlas.size_.height_ *= 2;
    atlas.pixels_.insert(atlas.pixels_.end(), orthographicFrame.pixels_.begin(), orthographicFrame.pixels_.end());
    std::cout << "Perspective lens and view bounds, camera tiles, film shift, overscan and reset passed\n";
    return atlas;
}

/**
 * @brief Exercise scene clipping with opaque depth, an emissive surface, and stock point coverage.
 * @param renderer Native backend used to render two independently clipped views.
 * @return Perspective and orthographic results stacked for the Three.js r187 comparison.
 */
XOS::Nerion::Image TestSceneClipping(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr std::array kPlanes{
        ClippingPlane{{1, 0.19f, -0.8f}, -0.014f},
        ClippingPlane{{-0.07f, 1, 0.11f}, 0.351f}};
    Scene scene;
    const auto front = std::make_shared<Mesh>(Geometry::Plane(2.8f, 1.9f), MeshBasicMaterial{{1, 0, 0, 1}});
    front->position_.z_ = 0.62f;
    scene.Add(front);
    MeshStandardMaterial emissive;
    emissive.color_ = {0, 0, 0, 1};
    emissive.emissive_ = {0, 1, 0, 1};
    const auto back = std::make_shared<Mesh>(Geometry::Plane(2.8f, 1.9f), emissive);
    back->position_.z_ = -0.55f;
    scene.Add(back);

    // One large point crosses the cutting plane. Its entire footprint follows its center.
    PointsMaterial points;
    points.color_ = {1, 0, 1, 1};
    points.size_ = 16;
    points.size_attenuation_ = false;
    scene.Add(std::make_shared<Points>(
        std::make_shared<const Geometry>(
            std::vector<PointVertex>{{{0.43f, 0.61f, 0.63f}}, {{0.30f, 0.68f, 0.63f}}}),
        points));
    scene.SetClippingPlanes(kPlanes);
    bool rejected = false;
    try {
        scene.SetClippingPlanes(std::array{ClippingPlane{{0, 0, 0}, 1}});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected && scene.ClippingPlanes().size() == 2, "Invalid planes changed the retained scene");

    PerspectiveCamera perspective{34, 0.1f, 12};
    OrthographicCamera orthographic{-1.6f, 1.6f, 1.2f, -1.2f, 0.1f, 12};
    perspective.position_.z_ = 4;
    orthographic.position_.z_ = 4;
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    auto perspectiveFrame = renderer.RenderToImage(SceneView{scene, perspective}, kSize);
    const auto orthoFrame = renderer.RenderToImage(SceneView{scene, orthographic}, kSize);
    const auto check = [](const Image& image, std::string_view stage) {
        try {
            // The front discards at center and must leave color and depth to the rear surface.
            ExpectPixel(image, 64, 45, {0, 255, 0, 255});
            ExpectPixel(image, 95, 45, {255, 0, 0, 255});
            ExpectPixel(image, 34, 45, {0, 0, 0, 255});
            ExpectPixel(image, 95, 76, {0, 0, 0, 255});
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::string(stage) + " clipping check failed. " + error.what());
        }
    };
    check(perspectiveFrame, "Perspective");
    check(orthoFrame, "Orthographic");
    ExpectPixel(orthoFrame, 75, 23, {255, 0, 255, 255});
    ExpectPixel(orthoFrame, 69, 18, {0, 255, 0, 255});

    // Two scenes with different uniform state render through consecutive Views in one frame.
    Scene unclipped;
    unclipped.Add(std::make_shared<Mesh>(Geometry::Plane(2.8f, 1.9f), MeshBasicMaterial{{0, 0, 1, 1}}));
    ViewGroup group;
    group.Add(SceneView{scene, orthographic}).SetBounds({0, 0, 128, 96});
    group.Add(SceneView{unclipped, orthographic}).SetBounds({128, 0, 128, 96});
    const auto pair = renderer.RenderToImage(group, {256, 96});
    ExpectPixel(pair, 64, 45, {0, 255, 0, 255});
    ExpectPixel(pair, 128 + 34, 45, {0, 0, 255, 255});

    // Keep part of a single stroke and splat, including the fast analytic line pipeline.
    Scene primitives;
    primitives.SetClippingPlanes(std::array{ClippingPlane{{1, 0, 0}, 0}});
    const std::array stroke{PointVertex{{-1.1f, 0.6f, 0}}, PointVertex{{1.1f, 0.6f, 0}}};
    const auto strokeGeometry = Line2::CreateGeometry(stroke, PrimitiveTopology::LINE_SEGMENTS);
    const auto line = std::make_shared<Line2>(strokeGeometry, LineMaterial{});
    line->material_.width_ = 9;
    line->material_.color_ = {1, 1, 0, 1};
    primitives.Add(line);
    primitives.Add(std::make_shared<GaussianSplats>(std::vector<GaussianSplat>{{
        .position_ = {0, -0.4f, 0},
        .scale_ = {0.27f, 0.27f, 0.27f},
        .color_ = {0, 0, 1, 0.85f},
    }}));
    for (const bool antialias : {false, true}) {
        line->material_.antialias_ = antialias;
        const auto clipped = renderer.RenderToImage(SceneView{primitives, orthographic}, kSize);
        ExpectPixel(clipped, 52, 23, {0, 0, 0, 255});
        ExpectPixel(clipped, 78, 23, {255, 255, 0, 255});
        ExpectPixel(clipped, 58, 63, {0, 0, 0, 255});
        Expect(ReadPixel(clipped, 68, 63)[2] > 90, "The retained half of a clipped Gaussian disappeared");
    }

    scene.SetSsaa({.samples_ = 4});
    check(renderer.RenderToImage(SceneView{scene, perspective}, kSize), "Perspective SSAA");
    scene.SetSsaa({.samples_ = 1});
    scene.SetClippingPlanes({});
    ExpectPixel(renderer.RenderToImage(SceneView{scene, orthographic}, kSize), 34, 45, {255, 0, 0, 255});

    perspectiveFrame.size_.height_ *= 2;
    perspectiveFrame.pixels_.insert(
        perspectiveFrame.pixels_.end(), orthoFrame.pixels_.begin(), orthoFrame.pixels_.end());
    std::cout << "Scene clipping, depth, whole points, supersampling and isolated Views passed\n";
    return perspectiveFrame;
}

/**
 * @brief Capture both local plane rules alongside a global plane and unclipped background material.
 * @param renderer Native backend used to exercise color, depth and material state changes.
 * @return Three rows per camera in disabled, any-plane and all-planes order.
 */
XOS::Nerion::Image TestMaterialClipping(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    // Offset the diagonal edge from exact pixel centers in the byte-for-byte browser fixture.
    constexpr std::array kLocal{
        ClippingPlane{{1, 0.12f, -0.1f}, -0.0537f},
        ClippingPlane{ {0.09f, 1, 0.1f},  -0.065f}
    };
    Scene scene;
    scene.SetClippingPlanes(std::array{
        ClippingPlane{{1, 0, 0}, 0.97f}
    });
    MeshStandardMaterial red;
    red.color_    = {0, 0, 0, 1};
    red.emissive_ = {1, 0, 0, 1};
    red.clipping_.SetPlanes(kLocal);
    const auto front    = std::make_shared<Mesh>(Geometry::Plane(2.83f, 1.91f), red);
    front->position_.z_ = 0.61f;
    scene.Add(front);
    const auto back = std::make_shared<Mesh>(
        Geometry::Plane(3.7f, 2.75f),
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    back->position_.z_ = -0.43f;
    scene.Add(back);

    PerspectiveCamera  perspective{34, 0.1f, 12};
    OrthographicCamera orthographic{-1.6f, 1.6f, 1.2f, -1.2f, 0.1f, 12};
    perspective.position_.z_ = orthographic.position_.z_ = 4;
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    Image sheet{
        {kSize.width_, 6 * kSize.height_},
        {}
    };
    for (const Camera* camera : std::array<const Camera*, 2>{&perspective, &orthographic}) {
        for (unsigned mode = 0; mode != 3; ++mode) {
            scene.local_clipping_enabled_                 = mode != 0;
            front->material_.clipping_.clip_intersection_ = mode == 2;
            const auto frame = renderer.RenderToImage(SceneView{scene, *camera}, kSize);
            // Global clipping still cuts this pixel when at least one local plane accepts it.
            ExpectPixel(frame, 13, 32, {0, 0, 0, 255});
            ExpectPixel(frame, 96, 30, {255, 0, 0, 255});
            constexpr Pixel redPixel{255, 0, 0, 255};
            constexpr Pixel bluePixel{0, 0, 255, 255};
            ExpectPixel(frame, 50, 30, mode == 1 ? bluePixel : redPixel);
            ExpectPixel(frame, 96, 62, mode == 1 ? bluePixel : redPixel);
            ExpectPixel(frame, 49, 65, mode == 0 ? redPixel : bluePixel);
            sheet.pixels_.insert(sheet.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
        }
    }

    // Changing the depth test sample must not shift the world's local cutting plane.
    scene.SetSsaa({.samples_ = 4});
    const auto sampled = renderer.RenderToImage(SceneView{scene, perspective}, kSize);
    ExpectPixel(sampled, 50, 30, {255, 0, 0, 255});
    ExpectPixel(sampled, 49, 65, {0, 0, 255, 255});

    // Put the active cut in the last legal slot. The preceding planes accept every point
    // in the any-plane mode and reject every point in the all-planes mode.
    scene.SetSsaa({.samples_ = 1});
    auto& local = front->material_.clipping_;
    std::array<ClippingPlane, kSceneClippingPlaneLimit> planes;
    planes.back() = kLocal.back();
    for (const bool intersection : {false, true}) {
        std::fill(planes.begin(), planes.end() - 1,
                  ClippingPlane{{0, 1, 0}, intersection ? -8.0f : 8.0f});
        local.SetPlanes(planes);
        local.clip_intersection_ = intersection;
        const auto frame = renderer.RenderToImage(SceneView{scene, perspective}, kSize);
        ExpectPixel(frame, 96, 30, {255, 0, 0, 255});
        ExpectPixel(frame, 96, 62, {0, 0, 255, 255});
    }
    return sheet;
}

/**
 * @brief Render ETC1S and both UASTC container variants at base and minified scales.
 * @param renderer Native backend verifying texture upload and mip selection.
 * @return Linear RGBA image for the r187 KTX2Loader comparison.
 */
XOS::Nerion::Image CaptureBasisTextures(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    auto asset = ModelLoader{}.Load(
        std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-basis-textures.gltf");
    std::array<std::shared_ptr<const Texture>, 6> maps;
    for (unsigned index = 0; index < maps.size(); ++index) {
        const auto name = (index < 3 ? "Base" : "Mip") + std::to_string(index % 3);
        const auto* group = asset.scene_->GetObjectByName(name);
        const auto* mesh  = group && group->Children().size() == 1
                                ? dynamic_cast<const Mesh*>(group->Children().front().get())
                                : nullptr;
        Expect(mesh && mesh->material_.map_, "Basis fixture lost its textured card");
        maps[index] = mesh->material_.map_;
        const auto& map = *maps[index];
        const auto  mips = map.MipImages();
        Expect(mips.size() == 6 && mips.front().size_ == PixelSize{40, 40} &&
                   mips.back().size_ == PixelSize{1, 1} &&
                   map.ColorSpace() == TextureColorSpace::SRGB &&
                   map.Sampling().mipmap_ == TextureSampling::Mipmap::NEAREST,
               "KTX2 import fell back to PNG or lost authored mip levels or sampler state");
    }
    for (unsigned index = 0; index < 3; ++index) {
        Expect(Texture::ImageSource(maps[index]) == Texture::ImageSource(maps[index + 3]) &&
                   maps[index + 3]->Coordinates().scale_.x_ == 5,
               "Transformed KTX2 binding did not share the backing texture");
    }
    for (unsigned level = 0; level < maps[1]->MipImages().size(); ++level) {
        Expect(maps[1]->MipImages()[level].pixels_ == maps[2]->MipImages()[level].pixels_,
               "Supercompression changed UASTC texels");
    }

    Scene scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{0, 192, 128, 0, 0.1f, 16};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    constexpr PixelSize kSize{192, 128};
    auto rendered = renderer.RenderToImage(view, kSize);

    // Replace one minified card with a generated chain as a negative control for the upload path.
    auto* mesh = dynamic_cast<Mesh*>(asset.scene_->GetObjectByName("Mip2")->Children().front().get());
    const auto& reference = maps[5];
    auto generated = std::make_shared<const Texture>(
        reference->GetImage(), reference->ColorSpace(), reference->Sampling());
    mesh->material_.map_ = Texture::WithCoordinates(generated, reference->Coordinates());
    Expect(ImageByteDifference(rendered, renderer.RenderToImage(view, kSize)) > 120,
           "Supplied mip levels did not affect native minification");
    std::cout << "KTX2 extension preference, six authored levels, Zstandard and mip upload passed\n";
    return rendered;
}

/**
 * @brief Capture a glTF instance scene before and after independent placement edits.
 * @param renderer Native device used for the asset and its edited pose.
 * @param binary Whether to open the matching GLB fixture.
 * @return Loaded pose and an edited pose with the same materials and scene camera.
 */
std::array<XOS::Nerion::Image, 2> CaptureGltfInstancing(XOS::Nerion::Isolated& renderer, bool binary) {
    using namespace XOS::Nerion;
    auto asset = ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} /
        (binary ? "gltf-instancing.glb" : "gltf-instancing.gltf"));
    auto* repeated = asset.scene_->GetObjectByName("Repeated");
    auto* sparse   = asset.scene_->GetObjectByName("Sparse");
    Expect(repeated && repeated->Children().size() == 3 && sparse && sparse->Children().size() == 2,
           "glTF instancing changed the number of mesh primitives or child nodes");
    // The ordinary child appears once, beneath the owning node and outside the instance array.
    auto* unlit  = dynamic_cast<InstancedMesh*>(repeated->Children()[1].get());
    auto* lit    = dynamic_cast<InstancedMesh*>(repeated->Children()[2].get());
    auto* second = dynamic_cast<InstancedMesh*>(sparse->Children()[0].get());
    Expect(unlit && lit && second && unlit->Count() == 4 && lit->Count() == 4 &&
               second->Count() == 2 && unlit->GetGeometry() == second->GetGeometry() &&
               unlit->Instances().data() == lit->Instances().data(),
           "Instances lost shared geometry, node-local placement data or primitive count");
    const auto* repeatedIds = unlit->Attribute("_ID");
    const auto* sparseIds   = second->Attribute("_ID");
    const auto  sparseMove  = second->GetMatrixAt(1);
    const auto  sparseBase  = second->GetMatrixAt(0);
    Expect(repeatedIds && sparseIds && repeatedIds->values_.front() == 411 &&
               sparseIds->values_.front() == 521 && sparseBase[12] == 0 && sparseMove[12] == 1.23f &&
               unlit->GetColorAt(0).x_ > 0.94f && unlit->GetMatrixAt(0)[5] == 1.34f,
           "Instance attribute normalization, sparse decoding or custom semantics were lost");
    const auto bounds = SceneBounds::From(*asset.scene_);
    Expect(bounds && bounds->maximum_.x_ > 15 && bounds->minimum_.x_ < -3,
           "Scene bounds omitted distributed instance placements");

    Scene scene;
    scene.Add(asset.scene_);
    auto key = std::make_shared<DirectionalLight>(Color{1, 0.9f, 0.79f, 1}, 2.2f);
    key->position_.Set(0.3f, 1.6f, 3.0f);
    scene.Add(std::move(key));
    OrthographicCamera camera{-4.8f, 4.8f, 3.2f, -3.2f, 0.1f, 16};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};
    renderer.SetTransparentBackground(false);
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    constexpr PixelSize kSize{192, 128};
    auto loaded = renderer.RenderToImage(view, kSize);
    const auto batches = renderer.LastMeshInstanceStats();
    Expect(batches.placements_ == 10 && batches.draw_calls_ == 4,
           "Expected ten visible glTF instances in four native draw commands");

    // Change one primitive without moving its sibling or losing the inactive array slots.
    auto matrix = unlit->GetMatrixAt(0);
    matrix[12] += 0.17f;
    matrix[13] += 1.15f;
    unlit->SetMatrixAt(0, matrix);
    unlit->SetColorAt(0, {61 / 255.0f, 194 / 255.0f, 1});
    Expect(lit->GetMatrixAt(0)[13] == 0 && unlit->Attribute("_ID") == repeatedIds,
           "Editing a placement affected another primitive or duplicated immutable custom data");
    unlit->SetCount(2);
    Expect(unlit->Capacity() == 4 && unlit->Count() == 2 && lit->Count() == 4,
           "Instance count did not limit just the active primitive's prefix");
    auto edited = renderer.RenderToImage(view, kSize);
    const auto editedBatches = renderer.LastMeshInstanceStats();
    Expect(editedBatches.placements_ == 9 && editedBatches.draw_calls_ == 4,
           "Editing changed the number of native instanced draws unexpectedly");
    Expect(ImageByteDifference(loaded, edited) > 10'000,
           "Editing instance transform, color and count did not affect drawing");
    std::cout << "glTF instancing placements, sparse attributes, shared data and independent edits passed\n"
              << "glTF native instance draws " << batches.draw_calls_ << " for " << batches.placements_
              << " placements, edited " << editedBatches.draw_calls_ << " for "
              << editedBatches.placements_ << " placements\n";
    return {std::move(loaded), std::move(edited)};
}

/**
 * @brief Render equivalent meshopt reference and compressed assets at two animation times.
 * @param renderer Device used to paint the compressed attribute and index streams.
 * @param filename Fixture container under the test assets directory.
 * @return Color before and after the decoded joint and Morph track are applied.
 */
std::array<XOS::Nerion::Image, 2> CaptureMeshopt(XOS::Nerion::Isolated& renderer, std::string_view filename) {
    using namespace XOS::Nerion;
    const auto asset  = ModelLoader{}.Load(std::filesystem::path{NXR_TEXTURE_FIXTURES} / filename);
    const auto meshes = asset.MorphMeshes();
    Expect(
        meshes.size() == 1 && meshes.front()->skin_ && asset.animations_.size() == 1 &&
            asset.animations_.front()->tracks_.size() == 3,
        "Meshopt import lost the skinned Morph mesh or its animated streams");
    const auto vertices = meshes.front()->GetGeometry()->Vertices();
    Expect(
        vertices.size() == 4 && vertices[1].position_.x_ == 0.74f &&
            vertices[3].position_.y_ == 0.71f && vertices[1].normal_.z_ == 1,
        "Meshopt did not reconstruct the sparse interleaved position or filtered normal");

    Scene scene;
    scene.Add(asset.scene_);
    auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0.1f, 0.3f, 1.5f);
    scene.Add(std::move(light));
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    const SceneView    view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    constexpr PixelSize kSize{96, 72};
    AnimationMixer      mixer;
    mixer.ClipAction(asset.animations_.front()).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    mixer.SetTime(0.75);
    auto posed = renderer.RenderToImage(view, kSize);
    Expect(
        meshes.front()->GetMorphWeights()->Values()[0] == 0.75f &&
            ImageByteDifference(rest, posed) > 10'000,
        "The decompressed animation did not change the visible pose");
    return {std::move(rest), std::move(posed)};
}

/**
 * @brief Reject invalid decoded offsets and avoid opening an unused fallback-only file.
 */
void TestMeshoptValidation() {
    using namespace XOS::Nerion;
    const std::filesystem::path assets{NXR_TEXTURE_FIXTURES};
    bool                        rejected = false;
    try {
        static_cast<void>(ModelLoader{}.Load(assets / "meshopt-invalid-sparse.glb"));
    } catch (const std::runtime_error& error) {
        rejected = std::string_view{error.what()}.find("decoded buffer validation") !=
                   std::string_view::npos;
    }
    Expect(rejected, "A decoded sparse offset outside its accessor was accepted");

    const auto temporary = XOS::Common::TemporaryDirectory::Create();
    Expect(static_cast<bool>(temporary), "Could not create a scoped meshopt test directory");
    const auto    path = temporary.GetValue().Path() / "fallback.gltf";
    std::ifstream input(assets / "meshopt-ext.gltf");
    std::string   source{std::istreambuf_iterator<char>{input}, {}};
    const auto    fallback = source.rfind("\"byteLength\"", source.find("\"fallback\": true"));
    Expect(fallback != std::string::npos, "Missing meshopt placeholder buffer");
    source.insert(fallback, "\"uri\": \"absent-fallback.bin\",\n      ");
    {
        std::ofstream output(path);
        output << source;
        Expect(static_cast<bool>(output), "Could not write the fallback meshopt case");
    }
    Expect(ModelLoader{}.Load(path).MorphMeshes().size() == 1, "Meshopt read a fallback-only URI");

    // Keep every decoded range valid while truncating just one compressed stream.
    const auto extension  = source.find("\"EXT_meshopt_compression\": {");
    const auto byteLength = source.find("\"byteLength\": ", extension);
    Expect(byteLength != std::string::npos, "Missing compressed range in the meshopt fixture");
    const auto start = byteLength + std::string_view{"\"byteLength\": "}.size();
    source.replace(start, source.find(',', start) - start, "1");
    {
        std::ofstream output(path);
        output << source;
        Expect(static_cast<bool>(output), "Could not write the truncated meshopt case");
    }
    rejected = false;
    try {
        static_cast<void>(ModelLoader{}.Load(path));
    } catch (const std::runtime_error& error) {
        rejected =
            std::string_view{error.what()}.find("meshopt bitstream") != std::string_view::npos;
    }
    Expect(rejected, "Meshopt accepted a truncated compressed stream");
}

/**
 * @brief Require compression, container and filter choice to preserve the resulting pixels.
 * @param renderer Backend used for every fixture capture.
 */
void TestMeshoptContainers(XOS::Nerion::Isolated& renderer) {
    const auto reference = CaptureMeshopt(renderer, "meshopt-reference.glb");
    for (const auto filename : {"meshopt-ext.gltf", "meshopt-khr.glb"}) {
        const auto compressed = CaptureMeshopt(renderer, filename);
        Expect(
            reference[0].pixels_ == compressed[0].pixels_ &&
                reference[1].pixels_ == compressed[1].pixels_,
            "Meshopt changed the independently decoded reference pixels");
    }
    TestMeshoptValidation();
}

/**
 * @brief Verify a line writes native depth into a shadow map used by a lit receiver.
 * @param renderer Device used for the forward and shadow passes.
 */
void TestLineShadow(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 128;
    const auto receiver = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    receiver->position_.y_ = -0.05f;
    receiver->receive_shadow_ = true;
    scene.Add(receiver);
    const auto line = std::make_shared<Line>(std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_STRIP,
        std::vector<Vertex>{{{-1.5f, 1, 0}}, {{0, 1, 0}}, {{1.5f, 1, 0}}}));
    scene.Add(line);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0, 5, 2);
    light->cast_shadow_ = true;
    light->shadow_.radius_ = 2;
    scene.Add(light);
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 0.1f, 20};
    camera.position_.Set(0, 6, 0);
    const SceneView view{scene, camera};
    constexpr PixelSize kSize{192, 192};
    const auto withoutCaster = renderer.RenderToImage(view, kSize);
    line->cast_shadow_ = true;
    const auto withCaster = renderer.RenderToImage(view, kSize);
    Expect(ShadowDifference(withoutCaster, withCaster) > 20,
           "A native line did not write depth into the directional shadow map");

    // Toggle wireframe on the caster and measure only the shadow coverage changes.
    line->cast_shadow_ = false;
    MeshBasicMaterial wire;
    wire.wireframe_ = true;
    const auto caster = std::make_shared<Mesh>(Geometry::Plane(2.4f, 1.5f), wire);
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    scene.Add(caster);
    // Put the caster before the near plane so the beauty pass cannot hide its own shadow.
    OrthographicCamera shadowCamera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    shadowCamera.position_.Set(0, 6, 0);
    const SceneView shadowView{scene, shadowCamera};
    const auto edgeClear = renderer.RenderToImage(shadowView, kSize);
    caster->cast_shadow_ = true;
    const auto edgeShadow = renderer.RenderToImage(shadowView, kSize);
    const auto edgePixels = ShadowDifference(edgeClear, edgeShadow);
    caster->material_.wireframe_ = false;
    const auto solidShadow = renderer.RenderToImage(shadowView, kSize);
    caster->cast_shadow_ = false;
    const auto solidClear  = renderer.RenderToImage(shadowView, kSize);
    const auto solidPixels = ShadowDifference(solidClear, solidShadow);
    std::cout << "Wireframe shadow pixels " << edgePixels << ", solid " << solidPixels << '\n';
    Expect(edgePixels > 20 && edgePixels < solidPixels,
           "A wireframe shadow should cover the edges instead of the entire mesh face");
}

/**
 * @brief Verify material clipping on opaque and masked casters in directional and point atlases.
 * @param renderer Native backend used for depth and lighting passes.
 */
void TestMaterialShadowClipping(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.local_clipping_enabled_ = true;
    scene.shadows_enabled_        = true;
    scene.shadow_map_size_        = 128;
    const auto receiver = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    receiver->position_.y_    = -0.05f;
    receiver->receive_shadow_ = true;
    scene.Add(receiver);
    const auto caster    = std::make_shared<Mesh>(Geometry::Plane(2.5f, 1.6f), MeshBasicMaterial{});
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    caster->material_.clipping_.SetPlanes(std::array{
        ClippingPlane{{1, 0, 0}, 0}
    });
    scene.Add(caster);
    const auto directional = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    directional->position_.Set(0, 5, 2);
    directional->cast_shadow_ = true;
    scene.Add(directional);
    const auto point = std::make_shared<PointLight>(Color{1, 1, 1, 1}, 28, 20);
    point->position_.Set(0, 4, 0.5f);
    point->cast_shadow_ = true;
    scene.Add(point);

    // The front of the camera lies below the caster, leaving only the floor's shadow visible.
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    camera.position_.Set(0, 6, 0);
    const SceneView   view{scene, camera};
    const auto        capture = [&] { return renderer.RenderToImage(view, {128, 128}); };
    MeshBasicMaterial maskedBasic;
    maskedBasic.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    maskedBasic.map_               = std::make_shared<Texture>(Image{
        1, 1, {255, 255, 255, 255}
    });
    MeshStandardMaterial maskedLit;
    maskedLit.alpha_test_ = 0.5f;
    maskedLit.map_        = maskedBasic.map_;
    // The flat cutout must cast from either side of its single geometric face.
    maskedLit.double_sided_ = true;
    const std::array<MeshMaterial, 3> materials{MeshBasicMaterial{}, maskedBasic, maskedLit};
    const auto                        planes  = caster->material_.clipping_;
    const auto                        thinMap = std::make_shared<Texture>(Image{
        1, 1, {255, 255, 255, 64}
    });
    MeshBasicMaterial                 thinBasic{
                        {1, 1, 1, 1},
                        thinMap
    };
    // Use deliberately unrelated red and alpha values to verify green-channel shadow coverage.
    auto mappedBasic = maskedBasic;
    mappedBasic.unlit_.alpha_map_ = std::make_shared<Texture>(Image{1, 1, {255, 64, 255, 255}});
    const auto splitAlpha = std::make_shared<Texture>(
        Image{2, 1, {255, 0, 255, 255, 255, 255, 255, 255}},
        TextureColorSpace::LINEAR,
        TextureSampling{.magnification_ = TextureSampling::Filter::NEAREST,
                        .minification_ = TextureSampling::Filter::NEAREST});
    MeshStandardMaterial thinLit;
    thinLit.map_          = thinMap;
    thinLit.double_sided_ = true;
    for (const bool usePoint : {false, true}) {
        directional->visible_ = !usePoint;
        point->visible_       = usePoint;
        for (const auto& material : materials) {
            // Test each light independently. A partial directional shadow must not mask a
            // failure to clip the point light's six-face atlas.
            caster->material_           = material;
            caster->material_.clipping_ = planes;
            caster->cast_shadow_        = false;
            const auto clear            = capture();
            caster->cast_shadow_        = true;
            const auto full             = capture();
            scene.SetClippingPlanes(std::array{
                ClippingPlane{{0, -1, 0}, 0.6f}
            });
            Expect(capture().pixels_ == full.pixels_, "A global plane changed the shadow caster");
            caster->material_.clipping_.clip_shadows_ = true;
            const auto partial                        = capture();
            const auto fullPixels                     = ShadowDifference(clear, full);
            const auto partialPixels                  = ShadowDifference(clear, partial);
            if (!(fullPixels > 400 && partialPixels > 100 && partialPixels * 4 < fullPixels * 3)) {
                throw std::runtime_error(
                    std::string{usePoint ? "Point" : "Directional"} + " light clipping measured " +
                    std::to_string(partialPixels) + " of " + std::to_string(fullPixels) +
                    " shadow pixels");
            }
            scene.local_clipping_enabled_ = false;
            Expect(
                capture().pixels_ == full.pixels_,
                "Disabling local clipping did not restore the full shadow");
            scene.local_clipping_enabled_ = true;
            scene.SetClippingPlanes({});
        }
        for (const auto& material : std::array<MeshMaterial, 2>{thinBasic, thinLit}) {
            caster->material_    = material;
            caster->cast_shadow_ = false;
            const auto clear     = capture();
            caster->cast_shadow_ = true;
            Expect(ShadowDifference(clear, capture()) > 100, "Expected an unmasked shadow");
            caster->material_.alpha_to_coverage_ = true;
            Expect(
                capture().pixels_ == clear.pixels_, "A sub-half coverage cast into the shadow map");
        }
        caster->material_    = mappedBasic;
        caster->cast_shadow_ = false;
        const auto clear     = capture();
        caster->cast_shadow_ = true;
        Expect(capture().pixels_ == clear.pixels_, "The green alpha map did not cut out the shadow");
        caster->material_.unlit_.alpha_cutoff_ = 0.2f;
        const auto solid = capture();
        Expect(ShadowDifference(clear, solid) > 100,
               "A passing green alpha map did not cast a shadow");
        /*
         * Keep the base UVs fixed and move the alpha lookup onto either clamped edge.
         * Only the edge with nonzero green should keep the full caster silhouette.
         */
        auto& alpha = caster->material_.unlit_.alpha_map_;
        alpha = Texture::WithCoordinates(splitAlpha, {.offset_ = {-1, 0}});
        Expect(capture().pixels_ == clear.pixels_, "The caster ignored its independent alpha UV");
        alpha = Texture::WithCoordinates(splitAlpha, {.offset_ = {1, 0}});
        Expect(capture().pixels_ == solid.pixels_, "The opaque alpha edge lost shadow coverage");
    }
    std::cout << "Material clipping, opaque and masked shadow silhouettes, directional and point "
                 "atlas passed\n";
}

/**
 * @brief Compare scene overrides, queue ordering, and original caster silhouettes.
 * @param renderer Device rendering the camera and shadow cases.
 * @return Three stacked frames for comparison against Three.js r187.
 */
XOS::Nerion::Image TestSceneMaterialOverride(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{96, 64};
    Scene scene;
    OrthographicCamera camera{0, 96, 64, 0, 0.1f, 12};
    camera.position_.z_ = 4;
    const auto add = [&](const MeshMaterial& material, float x, float z, float width,
                         float order, float y = 32, float height = 32) {
        auto mesh = std::make_shared<Mesh>(Geometry::Plane(width, height), material);
        mesh->position_.Set(x, y, z);
        mesh->render_order_ = order;
        scene.Add(mesh);
        return mesh;
    };
    MeshBasicMaterial blue{{0, 0, 1, 1}};
    blue.allow_override_ = false;
    add(blue, 48, -1, 100, -8, 32, 68);
    const auto first = add(MeshBasicMaterial{{1, 1, 0, 1}}, 30, 0.4f, 40, -3);
    MeshBasicMaterial green{{0, 1, 0, 1}};
    green.allow_override_ = false;
    add(green, 45, 0, 46, 2);
    MeshBasicMaterial translucent{{0, 1, 1, 1}};
    translucent.transparent_ = true;
    translucent.opacity_     = 0.5f;
    add(translucent, 62, 0.6f, 34, -4);
    MeshStandardMaterial glass;
    glass.transmission_ = 1;
    const auto glassNode = add(glass, 48, 0.4f, 10, -3, 55, 8);
    add(MeshBasicMaterial{{1, 1, 1, 1}}, 8, 0.6f, 8, 0, 55, 8)->layers_.Set(3);

    // The first instance has no authored red. Its color must still modulate the override.
    auto instances = std::make_shared<InstancedMesh>(
        Geometry::Plane(8, 8), MeshBasicMaterial{{0, 1, 1, 1}}, 2);
    for (unsigned index = 0; index < 2; ++index) {
        auto transform = instances->GetMatrixAt(index);
        transform[12]  = index ? 80.0f : 16.0f;
        transform[13]  = 56;
        instances->SetMatrixAt(index, transform);
    }
    instances->SetColorAt(0, {0.5f, 1, 1});
    scene.Add(instances);

    const SceneView view{scene, camera};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    MeshBasicMaterial replacement{{1, 0, 0, 1}};
    replacement.transparent_         = true;
    replacement.opacity_             = 0.5f;
    replacement.depth_write_override_ = false;
    scene.override_material_ = std::make_shared<const MeshMaterial>(replacement);

    // Authored glass keeps its draw slot but does not require a transmission capture.
    Detail::Compositor planner;
    const auto& frame = planner.Build(view, size, 1, {});
    Expect(std::ranges::none_of(frame.passes_, [](const auto& operation) {
        const auto* pass = std::get_if<Detail::DrawPass>(&operation);
        return pass && pass->transmission_start_;
    }), "An active scene override still captured a glass backdrop");
    planner.Finish(false);

    Image sheet{{size.width_, 3 * size.height_}, {}};
    const auto append = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    const auto blended = renderer.RenderToImage(view, size);
    ExpectPixel(blended, 28, 32, {0, 255, 0, 255});
    ExpectPixel(blended, 60, 32, {128, 127, 0, 255});
    ExpectPixel(blended, 16, 8, {64, 0, 127, 255});
    append(blended);

    scene.override_material_ = std::make_shared<const MeshMaterial>(MeshNormalMaterial{});
    const auto normals = renderer.RenderToImage(view, size);
    ExpectPixel(normals, 28, 32, {128, 128, 255, 255});
    ExpectPixel(normals, 8, 8, {0, 0, 255, 255});
    append(normals);
    scene.override_material_.reset();
    glassNode->visible_ = false;
    const auto original = renderer.RenderToImage(view, size);
    ExpectPixel(original, 28, 32, {255, 255, 0, 255});
    Expect(first->material_.color_.r_ == 1 && first->material_.color_.g_ == 1,
           "Replacing the camera material mutated the authored mesh");
    append(original);

    // Material replacement must invalidate even a fully converged retained View.
    scene.SetTaa(TaaOptions{.samples_per_frame_ = 16});
    const auto countDraws = [&] {
        const auto& shot = planner.Build(view, size, 1, {});
        const auto count = std::ranges::count_if(shot.passes_, [](const auto& operation) {
            return std::holds_alternative<Detail::DrawPass>(operation);
        });
        planner.Finish(true);
        return count;
    };
    Expect(countDraws() == 32 && countDraws() == 16 && countDraws() == 0,
           "The baseline scene did not converge in the retained View");
    scene.override_material_ = std::make_shared<const MeshMaterial>(replacement);
    Expect(countDraws() == 32, "Replacing the scene material reused the old temporal history");

    // Native line geometry and the camera-facing sprite quad keep their ordinary placements.
    Scene primitives;
    primitives.override_material_ = scene.override_material_;
    const auto segment = std::make_shared<Line>(std::make_shared<Geometry>(
        PrimitiveTopology::LINE_SEGMENTS, std::vector<Vertex>{{{10, 31.5f, 0}}, {{40, 31.5f, 0}}}));
    const auto sprite = std::make_shared<Sprite>();
    sprite->position_.Set(70, 32, 0);
    sprite->scale_.Set(12, 12, 1);
    primitives.Add(segment);
    primitives.Add(sprite);
    const auto primitiveImage = renderer.RenderToImage(SceneView{primitives, camera}, size);
    ExpectPixel(primitiveImage, 25, 32, {128, 0, 0, 255});
    ExpectPixel(primitiveImage, 70, 32, {128, 0, 0, 255});

    // An opted-out receiver exposes the caster's original Phong alpha-map silhouette even when
    // the override draws a solid mesh. Place the caster in front of the camera's near plane.
    Scene shadows;
    shadows.shadows_enabled_ = true;
    shadows.shadow_map_size_ = 128;
    MeshStandardMaterial receiverMaterial;
    receiverMaterial.allow_override_ = false;
    auto receiver = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), receiverMaterial);
    receiver->position_.y_ = -0.05f;
    receiver->receive_shadow_ = true;
    shadows.Add(receiver);
    MeshPhongMaterial casterMaterial;
    casterMaterial.double_sided_ = true;
    casterMaterial.alpha_test_ = 0.5f;
    casterMaterial.alpha_map_  = std::make_shared<Texture>(
        Image{{2, 1}, {255, 0, 255, 255, 0, 255, 0, 255}});
    const auto caster = std::make_shared<Mesh>(Geometry::Plane(2.5f, 1.6f), casterMaterial);
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    caster->cast_shadow_ = true;
    shadows.Add(caster);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0, 5, 2);
    light->cast_shadow_ = true;
    shadows.Add(light);
    OrthographicCamera shadowCamera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    shadowCamera.position_.Set(0, 6, 0);
    const SceneView shadowView{shadows, shadowCamera};
    const auto before = renderer.RenderToImage(shadowView, {128, 128});
    shadows.override_material_ = std::make_shared<const MeshMaterial>(MeshBasicMaterial{});
    const auto after = renderer.RenderToImage(shadowView, {128, 128});
    Expect(before.pixels_ == after.pixels_, "Scene override changed an authored shadow cutout");
    caster->cast_shadow_ = false;
    const auto clear = renderer.RenderToImage(shadowView, {128, 128});
    Expect(ShadowDifference(clear, after) > 100, "Authored shadow cutout cast no visible shadow");

    std::cout << "Scene overrides, authored queues, instance tint and original shadow cutouts passed\n";
    return sheet;
}

/**
 * @brief Verify that separate groups use their own alpha cutoff in a shared shadow atlas.
 * @param renderer Device rendering the light-space masks.
 */
void TestMaterialGroupShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 128;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    floor->position_.y_ = -0.05f;
    floor->receive_shadow_ = true;
    scene.Add(floor);
    const auto geometry = Geometry::Plane(2.5f, 1.6f);
    geometry->AddGroup(0, 3, 0);
    geometry->AddGroup(3, 3, 1);
    MeshPhongMaterial masked;
    masked.alpha_test_ = 0.5f;
    masked.alpha_map_ = std::make_shared<const Texture>(Image{{1, 1}, {255, 0, 255, 255}});
    masked.double_sided_ = true;
    MeshPhongMaterial visible;
    visible.double_sided_ = true;
    const auto caster = std::make_shared<Mesh>(geometry);
    caster->materials_ = {visible, masked};
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    scene.Add(caster);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0, 5, 2);
    light->cast_shadow_ = true;
    scene.Add(light);
    // Hide the caster from the beauty pass so only its light-space silhouette changes pixels.
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    camera.position_.Set(0, 6, 0);
    const SceneView view{scene, camera};
    const auto render = [&] { return renderer.RenderToImage(view, {128, 128}); };
    const auto clear = render();
    caster->cast_shadow_ = true;
    const auto clipped = render();
    caster->materials_[1] = visible;
    const auto full = render();
    const auto partialPixels = ShadowDifference(clear, clipped);
    const auto fullPixels = ShadowDifference(clear, full);
    Expect(partialPixels > 100 && partialPixels * 4 < fullPixels * 3,
           "A masked material group did not trim its part of the shadow silhouette");
    geometry->SetDrawRange(3, 3);
    caster->materials_[1] = masked;
    Expect(render().pixels_ == clear.pixels_, "An excluded material group still cast a shadow");
}

/**
 * @brief Verify geometry groups through the ordinary color, override and shadow entry points.
 * @param renderer Native device rendering the material groups and deformed vertices.
 * @return Packed WebGL comparison rows for original, ranged, morphed and scalar draws.
 */
XOS::Nerion::Image TestMaterialGroups(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{96, 64};
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    const auto addQuad = [&](float left, float right, float low, float high, float z) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (const auto position : {Vec3{left, low, z}, Vec3{right, low, z},
                                   Vec3{right, high, z}, Vec3{left, high, z}}) {
            vertices.push_back({position, {}, {0, 0, 1}});
        }
        for (const unsigned local : {0, 1, 2, 0, 2, 3}) {
            indices.push_back(base + local);
        }
    };
    addQuad(6, 26, 22, 42, 0.5f);
    addQuad(26, 46, 22, 42, 0.6f);
    addQuad(38, 62, 22, 42, 0.3f);
    addQuad(62, 76, 22, 42, 0.5f);
    addQuad(76, 90, 22, 42, 0.5f);
    addQuad(6, 90, 4, 15, 0.5f);
    MorphTarget raised;
    raised.positions_.assign(vertices.size(), {0, 4, 0});
    const SkinVertex rigid{{0, 0, 0, 0}, {1, 0, 0, 0}};
    auto skinVertices = std::vector(vertices.size(), rigid);
    const auto geometry = std::make_shared<const Geometry>(
        std::move(vertices), std::move(indices), std::move(skinVertices), std::vector{raised});
    geometry->AddGroup(6, 6, 1);  // The first group must move after opaque color for blending.
    geometry->AddGroup(0, 6, 0);
    geometry->AddGroup(12, 6, 2);
    geometry->AddGroup(18, 6, 3);
    geometry->AddGroup(24, 6, 7);
    geometry->AddGroup(std::numeric_limits<std::uint32_t>::max() - 1, DrawRange::all_, 0);

    MeshBasicMaterial blue{{0, 0, 1, 1}};
    blue.allow_override_ = false;
    const auto background = std::make_shared<Mesh>(Geometry::Plane(100, 68), blue);
    background->position_.Set(48, 32, -1);
    Scene scene;
    scene.Add(background);
    const auto mesh = std::make_shared<Mesh>(geometry);
    MeshBasicMaterial red{{1, 0, 0, 1}};
    MeshBasicMaterial green{{0, 1, 0, 1}};
    green.opacity_ = 0.5f;
    green.transparent_ = true;
    MeshBasicMaterial yellow{{1, 1, 0, 1}};
    yellow.allow_override_ = false;
    MeshBasicMaterial hidden;
    hidden.visible_ = false;
    const std::vector<MeshMaterial> materials{red, green, yellow, hidden};
    mesh->materials_ = materials;
    scene.Add(mesh);
    OrthographicCamera camera{0, 96, 64, 0, 0.1f, 12};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Image sheet{{kSize.width_, 4 * kSize.height_}, {}};
    const auto append = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    const auto full = renderer.RenderToImage(view, kSize);
    ExpectPixel(full, 16, 32, {255, 0, 0, 255});
    ExpectPixel(full, 41, 32, {128, 255, 0, 255});
    ExpectPixel(full, 70, 32, {0, 0, 255, 255});
    ExpectPixel(full, 83, 32, {0, 0, 255, 255});
    ExpectPixel(full, 40, 56, {0, 0, 255, 255});
    append(full);
    geometry->SetDrawRange(3, 12);
    Detail::Compositor planner;
    const auto& plan = planner.Build(view, kSize, 1, {});
    Expect(plan.draws_.size() == 4, "Material groups did not filter invisible or missing slots");
    const std::array<DrawRange, 3> ranges{{{3, 3}, {12, 3}, {6, 6}}};
    const auto snapshot = Geometry::Snapshot(geometry);
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto& draw = plan.draws_[index + 1];
        Expect(draw.geometry_ == snapshot && draw.range_ == ranges[index],
               "A material group changed the source elements or their render queue");
    }
    planner.Finish(false);
    append(renderer.RenderToImage(view, kSize));

    geometry->SetDrawRange(0);
    mesh->SetMorphWeight(0, 1);
    scene.override_material_ = std::make_shared<const MeshMaterial>(
        MeshBasicMaterial{{1, 0, 1, 1}});
    const auto morphed = renderer.RenderToImage(view, kSize);
    ExpectPixel(morphed, 16, 20, {255, 0, 255, 255});
    ExpectPixel(morphed, 53, 20, {255, 255, 0, 255});
    append(morphed);
    scene.override_material_.reset();
    mesh->SetMorphWeight(0, 0);
    mesh->materials_.clear();
    const auto scalar = renderer.RenderToImage(view, kSize);
    ExpectPixel(scalar, 40, 56, {255, 255, 255, 255});
    append(scalar);

    // Skin and morph must be retained once for every material slot, including the sorted tail.
    const auto joint = std::make_shared<Group>();
    joint->position_.y_ = 4;
    scene.Add(joint);
    auto skin = std::make_shared<Skin>();
    skin->joints_.emplace_back(joint);
    skin->inverse_bind_.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    mesh->skin_ = skin;
    mesh->SetMorphWeight(0, 1);
    mesh->materials_ = materials;
    const auto& skinPlan = planner.Build(view, kSize, 1, {});
    const auto& pose = skinPlan.draws_[1].pose_;
    Expect(pose && pose->palette_.size() == 1 && pose->morph_.size() == 1,
           "Grouped mesh lost its shared animation data");
    for (std::size_t index = 2; index < skinPlan.draws_.size(); ++index) {
        Expect(skinPlan.draws_[index].pose_ == pose, "A material group copied its mesh pose");
    }
    planner.Finish(false);
    const auto skinned = renderer.RenderToImage(view, kSize);
    ExpectPixel(skinned, 16, 16, {255, 0, 0, 255});
    ExpectPixel(skinned, 53, 16, {255, 255, 0, 255});
    ExpectPixel(skinned, 16, 38, {0, 0, 255, 255});

    // A stock non-indexed box already supplies the six directional material slots.
    const auto box = Geometry::Box();
    Expect(box->Groups().size() == 6 && box->Groups()[0].range_.first_ == 18 &&
               box->Groups()[4].range_.first_ == 0,
           "Box geometry did not expose directional material slots");
    geometry->ClearGroups();
    ExpectPixel(renderer.RenderToImage(view, kSize), 16, 32, {0, 0, 255, 255});
    TestMaterialGroupShadows(renderer);
    std::cout << "Geometry groups, draw ranges, queue order and shared skin/morph pose passed\n";
    return sheet;
}

/**
 * @brief Verify vertex alpha morphs in both basic and lit shadow-mask pipelines.
 * @param renderer Device under test.
 */
void TestMorphColorShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 128;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    floor->position_.y_ = -0.05f;
    floor->receive_shadow_ = true;
    scene.Add(floor);

    const auto plane = Geometry::Plane(2.5f, 1.6f);
    const auto vertices = plane->Vertices();
    const auto indices = plane->Indices();
    MorphTarget fade;
    fade.colors_.assign(vertices.size(), Color{0, 0, 0, -0.8f});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>{}, std::vector{fade});
    MeshBasicMaterial cutout;
    cutout.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    cutout.unlit_.alpha_cutoff_ = 0.5f;
    MeshStandardMaterial lit;
    lit.alpha_test_ = 0.5f;
    lit.double_sided_ = true;
    const auto caster = std::make_shared<Mesh>(geometry);
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    scene.Add(caster);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0, 5, 2);
    light->cast_shadow_ = true;
    scene.Add(light);
    // Place the caster before the camera's near plane to isolate its shadow.
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    camera.position_.Set(0, 6, 0);
    const SceneView view{scene, camera};
    const auto render = [&] { return renderer.RenderToImage(view, {128, 128}); };
    const auto clear = render();
    caster->cast_shadow_ = true;
    /*
     * The passing green-channel mask stays bound while the source vertex color
     * becomes transparent. The shadow shader must consume the deformed color.
     */
    auto separateAlpha = cutout;
    separateAlpha.unlit_.alpha_map_ = std::make_shared<Texture>(Image{1, 1, {255, 200, 255, 255}});
    for (const auto& material : std::array<MeshMaterial, 3>{cutout, lit, separateAlpha}) {
        caster->material_ = material;
        caster->SetMorphWeight(0, 0);
        Expect(ShadowDifference(clear, render()) > 100, "The opaque pose did not cast a shadow");
        caster->SetMorphWeight(0, 1);
        Expect(render().pixels_ == clear.pixels_, "Morphed vertex alpha did not cut out the shadow");
    }
}

/**
 * @brief Compare absolute and delta morphs, including animated normals and linear RGBA.
 * @param renderer Native renderer selected for this test.
 * @return Three rows for comparison with a stock Three.js absolute morph scene.
 */
XOS::Nerion::Image TestMorphColors(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{96, 64};
    const std::vector<Vertex> vertices{
        {{8, 20, 0}, {}, {0, 0, 1}}, {{40, 20, 0}, {}, {0, 0, 1}},
        {{40, 44, 0}, {}, {0, 0, 1}}, {{8, 44, 0}, {}, {0, 0, 1}},
        {{53, 20, 0}, {}, {0, 0, 1}}, {{85, 20, 0}, {}, {0, 0, 1}},
        {{85, 44, 0}, {}, {0, 0, 1}}, {{53, 44, 0}, {}, {0, 0, 1}}};
    const std::vector<std::uint32_t> indices{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    const std::vector baseColors(vertices.size(), Color{0.25f, 0.40f, 0.65f, 0.75f});
    const auto target = [&](float x, float y, Vec3 normal, Color color) {
        MorphTarget shape;
        shape.relative_ = false;
        for (const auto& vertex : vertices) {
            shape.positions_.push_back({vertex.position_.x_ + x, vertex.position_.y_ + y, 0});
        }
        shape.normals_.assign(vertices.size(), normal);
        shape.colors_.assign(vertices.size(), color);
        return shape;
    };
    const auto makeGeometry = [&](std::vector<MorphTarget>&& targets) {
        const auto geometry = std::make_shared<const Geometry>(
            std::vector{vertices}, std::vector{indices}, std::vector<SkinVertex>{},
            std::move(targets), std::vector<Geometry::SecondaryUv>{}, std::vector{baseColors});
        geometry->AddGroup(0, 6, 0);
        geometry->AddGroup(6, 6, 1);
        return geometry;
    };
    const auto absolute = makeGeometry({
        target(4, 0, {0, 0.6f, 0.8f}, {0.72f, 0.18f, 0.5f, 0.3f}),
        target(-2, 4, {0.6f, 0, 0.8f}, {0.30f, 0.68f, 0.2f, 0.6f})});
    const auto deltas = absolute->MorphTargets();
    Expect(deltas[0].relative_ && deltas[0].positions_[0].x_ == 4,
           "An absolute shape was not converted into a relative delta");
    const auto equivalent = makeGeometry(std::vector<MorphTarget>{deltas.begin(), deltas.end()});
    Scene scene;
    MeshBasicMaterial translucent;
    translucent.transparent_ = true;
    const std::array<MeshMaterial, 2> materials{translucent, MeshNormalMaterial{}};
    const auto add = [&](const std::shared_ptr<const Geometry>& geometry) {
        auto mesh = std::make_shared<Mesh>(geometry);
        mesh->materials_.assign(materials.begin(), materials.end());
        scene.Add(mesh);
        return mesh;
    };
    const auto a = add(absolute);
    const auto b = add(equivalent);
    OrthographicCamera camera{0, 96, 64, 0, 0.1f, 12};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetClearColor({0.04f, 0.05f, 0.12f, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const std::array<std::array<float, 2>, 3> weights{{{0, 0}, {0.5f, 0.25f}, {1, -0.25f}}};
    Image sheet{{kSize.width_, kSize.height_ * static_cast<unsigned>(weights.size())}, {}};
    for (const auto& pose : weights) {
        a->visible_ = true;
        b->visible_ = false;
        a->GetMorphWeights()->Set(pose);
        const auto frame = renderer.RenderToImage(view, kSize);
        a->visible_ = false;
        b->visible_ = true;
        b->GetMorphWeights()->Set(pose);
        Expect(frame.pixels_ == renderer.RenderToImage(view, kSize).pixels_,
               "Absolute and equivalent relative attributes produced different pixels");
        sheet.pixels_.insert(sheet.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
    }

    // Exercise all 128 position-plus-color targets, including the last tagged RGBA record.
    MorphTarget shift;
    shift.positions_.assign(vertices.size(), {0, 8, 0});
    shift.colors_.assign(vertices.size(), {0, -0.25f, 0, 0});
    const auto dense = add(makeGeometry(std::vector<MorphTarget>(MorphWeights::capacity_, shift)));
    b->visible_ = false;
    std::vector contributions(MorphWeights::capacity_, 1.0f / MorphWeights::capacity_);
    dense->GetMorphWeights()->Set(contributions);
    const auto crowded = renderer.RenderToImage(view, kSize);
    Expect(ReadPixel(crowded, 20, 17)[1] > 25 && ReadPixel(crowded, 20, 17)[1] < 36,
           "The active morph record limit dropped a color or position contribution");

    // Point-only shaders keep their compact position and RGBA representation.
    const PointVertex basePoint{{20.25f, 20.25f, 0}, {1, 0, 0, 1}};
    const PointVertex endPoint{{34.25f, 34.25f, 0}, {0, 1, 1, 0.5f}};
    MorphTarget pointTarget;
    pointTarget.relative_ = false;
    pointTarget.positions_ = {endPoint.position_};
    pointTarget.colors_ = {endPoint.color_};
    const auto animatedPoint = std::make_shared<Points>(std::make_shared<const Geometry>(
        std::vector{basePoint}, std::vector<Vec2>{}, std::vector{pointTarget}));
    const auto bakedPoint = std::make_shared<Points>(std::make_shared<const Geometry>(
        std::vector{endPoint}));
    for (const auto& points : {animatedPoint, bakedPoint}) {
        points->material_.size_ = 8;
        points->material_.vertex_colors_ = true;
        points->material_.force_quads_ = true;
    }
    Scene points;
    points.Add(animatedPoint);
    points.Add(bakedPoint);
    const SceneView pointsView{points, camera};
    animatedPoint->SetMorphWeight(0, 1);
    bakedPoint->visible_ = false;
    const auto pointFrame = renderer.RenderToImage(pointsView, kSize);
    animatedPoint->visible_ = false;
    bakedPoint->visible_ = true;
    Expect(pointFrame.pixels_ == renderer.RenderToImage(pointsView, kSize).pixels_,
           "An absolute point target did not match its baked position, color and alpha");
    TestMorphColorShadows(renderer);
    std::cout << "Absolute and relative mesh morphs, RGBA coverage and 128 mixed targets passed\n";
    return sheet;
}

/**
 * @brief Verify that a morph override affects only the selected instance's shadow.
 * @param renderer Native device rendering the directional atlas.
 */
void TestInstanceMorphShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 128;
    const auto floor = std::make_shared<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    floor->position_.y_ = -0.05f;
    floor->receive_shadow_ = true;
    scene.Add(floor);
    const auto plane = Geometry::Plane(1.3f, 1.6f);
    const auto vertices = plane->Vertices();
    const auto indices = plane->Indices();
    MorphTarget fade;
    fade.colors_.assign(vertices.size(), Color{0, 0, 0, -0.8f});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>{}, std::vector{fade});
    MeshBasicMaterial material;
    material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    const auto caster = std::make_shared<InstancedMesh>(geometry, material, 2);
    caster->position_.y_ = 1;
    caster->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    for (std::size_t slot = 0; slot < 2; ++slot) {
        auto matrix = caster->GetMatrixAt(slot);
        matrix[12] = slot ? 1.0f : -1.0f;
        caster->SetMatrixAt(slot, matrix);
    }
    scene.Add(caster);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0, 5, 2);
    light->cast_shadow_ = true;
    scene.Add(light);
    // The camera begins below the casters, so visible differences come only from the atlas.
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    camera.position_.Set(0, 6, 0);
    const SceneView view{scene, camera};
    const auto render = [&] { return renderer.RenderToImage(view, {128, 128}); };
    const auto clear = render();
    caster->cast_shadow_ = true;
    const auto full = render();
    // These casters are between the eye and the near plane. Keep both atlas entries but
    // submit only the receiver to the camera. Disabling camera culling is a pixel control.
    Detail::Compositor planner;
    const auto& plan = planner.Build(view, {128, 128}, 1, {});
    const auto pass = std::ranges::find_if(plan.passes_, [](const auto& entry) {
        return std::holds_alternative<Detail::DrawPass>(entry);
    });
    Expect(pass != plan.passes_.end(), "Missing camera draw pass for offscreen casters");
    const auto& draw = std::get<Detail::DrawPass>(*pass);
    Expect(draw.count_ == 1 && draw.shadows_ && draw.shadows_->casters_.size() == 2 &&
               draw.shadows_->standalone_count_ == 2 &&
               draw.shadows_->standalone_first_ == draw.first_ + draw.count_,
           "An offscreen instance was submitted to the camera or removed from the atlas");
    planner.Finish(true);
    caster->frustum_culled_ = false;
    Expect(render().pixels_ == full.pixels_, "Camera culling changed an offscreen caster's shadow");
    caster->frustum_culled_ = true;

    caster->SetMorphAt(1, std::array{1.0f});
    const auto partial = render();
    const auto covered = ShadowDifference(clear, partial);
    Expect(covered > 200 && covered * 4 < ShadowDifference(clear, full) * 3,
           "An instance morph changed both shadows or neither shadow");
    caster->SetCount(1);
    Expect(render().pixels_ == partial.pixels_, "The faded instance still cast a shadow");

    // Exercise enough distinct masks to use the ranged GLES upload. The undeformed control
    // contains only the placements whose weighted alpha stays above the same material cutoff.
    constexpr std::size_t kDenseSlots = 24;
    constexpr std::size_t kSolidMasks = kDenseSlots / 2;
    caster->visible_   = false;
    const auto dense   = scene.CreateChild<InstancedMesh>(geometry, material, kDenseSlots);
    const auto control = scene.CreateChild<InstancedMesh>(geometry, material, kSolidMasks);
    for (const auto& group : {dense, control}) {
        group->cast_shadow_ = true;
        group->position_.y_ = caster->position_.y_;
        group->rotation_    = caster->rotation_;
    }
    for (std::size_t slot = 0; slot < kDenseSlots; ++slot) {
        auto local = dense->GetMatrixAt(slot);
        local[0]   = 0.45f;
        local[5]   = 0.45f;
        local[12]  = 0.78f * static_cast<float>(slot / 6) - 1.17f;
        local[13]  = 0.65f * static_cast<float>(slot % 6) - 1.625f;
        dense->SetMatrixAt(slot, local);
        // All weights are distinct and nonzero. Odd slots fall below the cutoff of 0.5.
        const bool keep      = slot % 2 == 0;
        const auto variation = static_cast<float>(slot) / 200;
        dense->SetMorphAt(slot, std::array{(keep ? 0.20f : 0.80f) + variation});
        if (keep) {
            control->SetMatrixAt(slot / 2, local);
        }
    }
    control->visible_    = false;
    const auto streamed = render();
    control->visible_     = true;
    dense->visible_       = false;
    const auto reference = render();
    Expect(ShadowDifference(clear, reference) > 200 && streamed.pixels_ == reference.pixels_,
           "Distinct instance weights changed or erased the expected shadow silhouettes");
}

/**
 * @brief Compare tinted, separately drawn instances with native instanced batches.
 * @param renderer Native backend used for the color and shadow comparisons.
 * @param absolute Whether target arrays are authored as full attribute values.
 * @return Matched full-count and edited-prefix frames.
 */
XOS::Nerion::Image CaptureInstanceMorphs(XOS::Nerion::Isolated& renderer, bool absolute) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr std::size_t kCount = 12;
    const std::vector<Vertex> vertices{
        {{-8, -5, 0}, {}, {0, 0, 1}}, {{-1, -5, 0}, {}, {0, 0, 1}},
        {{-1,  5, 0}, {}, {0, 0, 1}}, {{-8,  5, 0}, {}, {0, 0, 1}},
        {{ 1, -5, 0}, {}, {0, 0, 1}}, {{ 8, -5, 0}, {}, {0, 0, 1}},
        {{ 8,  5, 0}, {}, {0, 0, 1}}, {{ 1,  5, 0}, {}, {0, 0, 1}}};
    MorphTarget raise;
    raise.positions_.assign(vertices.size(), {4, 4, 0});
    raise.normals_.assign(vertices.size(), {0, 0.6f, -0.2f});
    raise.colors_.assign(vertices.size(), {-0.25f, 0.36f, 0.1f, -0.65f});
    MorphTarget lower;
    lower.positions_.assign(vertices.size(), {-4, -3, 0});
    lower.normals_.assign(vertices.size(), {0.6f, 0, -0.2f});
    lower.colors_.assign(vertices.size(), {-0.10f, 0.1f, 0.28f, -0.2f});
    constexpr Color kBaseColor{0.7f, 0.24f, 0.25f, 1};
    if (absolute) {
        // Author the same target shapes in absolute space to test the retained base RGB weight.
        for (auto* shape : {&raise, &lower}) {
            shape->relative_ = false;
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                shape->positions_[i].x_ += vertices[i].position_.x_;
                shape->positions_[i].y_ += vertices[i].position_.y_;
                shape->normals_[i].z_   += vertices[i].normal_.z_;
                auto& color = shape->colors_[i];
                color.r_ += kBaseColor.r_;
                color.g_ += kBaseColor.g_;
                color.b_ += kBaseColor.b_;
                color.a_ += kBaseColor.a_;
            }
        }
    }
    const auto geometry = std::make_shared<const Geometry>(
        std::vector{vertices}, std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7},
        std::vector<SkinVertex>{}, std::vector{raise, lower}, std::vector<Geometry::SecondaryUv>{},
        std::vector(vertices.size(), kBaseColor));
    geometry->AddGroup(0, 6, 0);
    geometry->AddGroup(6, 6, 1);
    MeshBasicMaterial basic;
    basic.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    const auto instances = std::make_shared<InstancedMesh>(geometry, basic, kCount);
    instances->materials_ = {basic, MeshNormalMaterial{}};
    Scene scene;
    scene.Add(instances);
    Scene reference;
    std::vector<std::shared_ptr<InstancedMesh>> expected;
    constexpr std::array<std::array<float, 2>, 4> kPoses{{
        {0, 0}, {1, 0}, {0, 1}, {0.5f, 0.25f}}};
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        const float x = 16.0f + 32.0f * (slot % 4);
        const float y = 16.0f + 32.0f * (slot / 4);
        auto matrix = instances->GetMatrixAt(slot);
        matrix[12] = x;
        matrix[13] = y;
        instances->SetMatrixAt(slot, matrix);
        // Include zero blue on a moving slot so tint cannot be emulated by dividing deltas.
        const Vec3 tint{0.75f, slot % 2 ? 0.75f : 0.5f, slot == 2 ? 0.0f : 0.875f};
        instances->SetColorAt(slot, tint);
        // Slot zero inherits a rigid pose. Vulkan must still find the shared delta stream.
        if (slot != 0) {
            instances->SetMorphAt(slot, kPoses[slot % kPoses.size()]);
        }
        auto mesh = std::make_shared<InstancedMesh>(geometry, basic, 1);
        mesh->SetMatrixAt(0, matrix);
        mesh->SetColorAt(0, tint);
        mesh->materials_ = instances->materials_;
        reference.Add(mesh);
        expected.push_back(std::move(mesh));
    }
    OrthographicCamera camera{0, 128, 96, 0, 0.1f, 12};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    const SceneView individual{reference, camera};
    renderer.SetClearColor({0.04f, 0.05f, 0.12f, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Image sheet{{kSize.width_, 2 * kSize.height_}, {}};
    for (unsigned row = 0; row < 2; ++row) {
        if (row == 1) {
            instances->SetMorphWeight(0, 0.35f);
            instances->ClearMorphAt(3);
            instances->SetCount(kCount - 1);
            Mesh source{geometry};
            source.GetMorphWeights()->Set(std::array{-0.25f, 0.75f});
            instances->SetMorphAt(1, source);
            source.SetMorphWeight(0, 0.2f);
            Expect(instances->GetMorphAt(1)[0] == -0.25f, "Instance captured a mutable source pose");
        }
        for (std::size_t slot = 0; slot < kCount; ++slot) {
            expected[slot]->visible_ = slot < instances->Count();
            expected[slot]->SetMorphAt(0, instances->GetMorphAt(slot));
        }
        const auto drawn = renderer.RenderToImage(view, kSize);
        const auto stats = renderer.LastMeshInstanceStats();
        Expect(
            stats.placements_ == instances->Count() * 2 && stats.draw_calls_ == 2,
            "Mixed per-slot morphs did not retain one native batch per material group");
        // Pixel equivalence alone would also pass with the larger native placement records.
        const auto bases =
            renderer.GetBackend() == Backend::VULKAN || renderer.GetBackend() == Backend::D3D12
                ? stats.draw_calls_ * sizeof(Detail::RasterInstanceBasis)
                : 0;
        Expect(
            stats.uploaded_bytes_ + stats.reused_bytes_ ==
                stats.placements_ * sizeof(Detail::CompactRasterInstance) + bases,
            "A shared-basis Morph batch uploaded redundant placement matrices");
        const auto separated  = renderer.RenderToImage(individual, kSize);
        const auto standalone = renderer.LastMeshInstanceStats();
        Expect(standalone.draw_calls_ == standalone.placements_ &&
                   standalone.placements_ == instances->Count() * 2,
               "The reference used a batched draw instead of the per-placement fallback");
        Expect(drawn.pixels_ == separated.pixels_,
               "Batched morphs changed position, normal, color or cutoff");
        sheet.pixels_.insert(sheet.pixels_.end(), drawn.pixels_.begin(), drawn.pixels_.end());
    }
    if (!absolute) {
        /*
         * Each sample shares the same positioned and morphed packets. Compare with
         * separate meshes to catch stale pose bindings or an omitted sample offset.
         */
        constexpr unsigned kSamples = 4;
        SceneView          sampled{scene, camera};
        SceneView          sampledReference{reference, camera};
        sampled.SetSsaa(SsaaOptions{kSamples, false});
        sampledReference.SetSsaa(SsaaOptions{kSamples, false});
        const auto rendered = renderer.RenderToImage(sampled, kSize);
        const auto stats    = renderer.LastMeshInstanceStats();
        Expect(
            stats.draw_calls_ == 2 * kSamples && stats.placements_ == 2 * kSamples * (kCount - 1) &&
                rendered.pixels_ == renderer.RenderToImage(sampledReference, kSize).pixels_,
            "Jittered camera samples changed batched Morph poses or pixel coverage");
        if (renderer.GetBackend() == Backend::D3D12) {
            /*
             * Both material groups can bind the same placements for all later samples.
             */
            const auto firstSampleBytes =
                2 * (sizeof(Detail::RasterInstanceBasis) +
                     (kCount - 1) * sizeof(Detail::CompactRasterInstance));
            Expect(
                stats.uploaded_bytes_ <= firstSampleBytes &&
                    stats.reused_bytes_ >= (kSamples - 1) * firstSampleBytes,
                "D3D12 rebuilt the placement buffers in later jittered samples");
        }
    }
    return sheet;
}

/**
 * @brief Verify a pose whose 128 authored color/vector targets and tint exceed inline storage.
 * @param renderer Device that must bind the complete pose and preserve any camera override.
 */
void TestInstanceMorphTintCapacity(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{64, 64};
    const auto plane = Geometry::Plane(2, 2);
    const auto vertices = plane->Vertices();
    const auto indices = plane->Indices();
    MorphTarget shape;
    shape.positions_.assign(vertices.size(), {1, 0, 0});
    shape.colors_.assign(vertices.size(), {0.25f, 0.25f, 0.25f, 0});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()), std::vector<SkinVertex>{},
        std::vector<MorphTarget>(MorphWeights::capacity_, shape),
        std::vector<Geometry::SecondaryUv>{},
        std::vector(vertices.size(), Color{0.5f, 0.25f, 0.5f, 1}));
    const auto mesh = std::make_shared<InstancedMesh>(geometry, MeshBasicMaterial{}, 1);
    mesh->SetColorAt(0, {0.5f, 0.5f, 0.5f});
    const std::vector weights(MorphWeights::capacity_, 1.0f / MorphWeights::capacity_);
    mesh->SetMorphAt(0, weights);
    Scene scene;
    scene.Add(mesh);
    OrthographicCamera camera{-3, 3, 3, -3, 0.1f, 8};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    ExpectPixel(renderer.RenderToImage(view, kSize), 43, 32, {128, 96, 128, 255}, 1);
    // The override tint still belongs to the surface, after the vertex adjustment.
    scene.override_material_ = std::make_shared<const MeshMaterial>(
        MeshBasicMaterial{{0.5f, 1, 1, 1}});
    ExpectPixel(renderer.RenderToImage(view, kSize), 43, 32, {64, 96, 128, 255}, 1);
}

/**
 * @brief Verify overlap, distance limit and atlas placement for perspective and orthographic views.
 */
void TestSunShadowPlans() {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;
    const auto mesh = scene.CreateChild<Mesh>(Geometry::Box(), MeshStandardMaterial{});
    mesh->cast_shadow_ = mesh->receive_shadow_ = true;

    // The sun follows an ordinary light in the atlas. Cascade indices must be absolute.
    const auto fixed = scene.CreateChild<DirectionalLight>();
    const auto sun   = scene.CreateChild<SunLight>();
    fixed->cast_shadow_ = true;
    sun->cast_shadow_   = true;
    sun->position_.Set(1, 5, 2);
    sun->shadow_.far_plane_ = 64;

    PerspectiveCamera perspective{60, 1, 100};
    OrthographicCamera orthographic{-3, 3, 3, -3, 1, 100};
    Detail::Compositor planner;
    for (auto* camera : std::array<Camera*, 2>{&perspective, &orthographic}) {
        camera->position_.Set(0, 2, 6);
        camera->LookAt(0, 0, 0);
        const SceneView view{scene, *camera};
        const auto& frame = planner.Build(view, {128, 96}, 1, {});
        Expect(frame.shadow_plans_.size() == 1, "The sun did not produce a camera shadow plan");
        const auto& plan        = *frame.shadow_plans_.front();
        const auto& nearCascade = plan.uniforms_.cascades_[1];
        const auto& farCascade  = plan.uniforms_.cascades_[2];
        const auto tile         = plan.Tile(1);
        // Near=1 and far=64 put the blended uniform/logarithmic split at 20.25.
        Expect(plan.faces_ == 3 && plan.cascade_faces_ == 0b110 &&
                   plan.uniforms_.lights_[1].x == 2 && nearCascade.y == 20.25f &&
                   farCascade.x == nearCascade.z && farCascade.y == 64 &&
                   tile.x_ == 258 && tile.y_ == 2 && tile.width_ == 252 && tile.height_ == 252,
               "Sun cascade depth intervals, atlas offset or filter inset are inconsistent");
        planner.Finish(true);
    }
}

/**
 * @brief Compare opaque depth batches against individually submitted silhouettes.
 * @param renderer Backend that must preserve rigid, morphed and mirrored depths.
 * @return Both camera views of the optimized full-range shadow receivers.
 */
XOS::Nerion::Image TestOpaqueShadowInstances(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;
    const auto receiver =
        scene.CreateChild<Mesh>(Geometry::Box(5, 0.1f, 5), MeshStandardMaterial{});
    receiver->position_.y_    = -0.05f;
    receiver->receive_shadow_ = true;
    const auto light          = scene.CreateChild<SunLight>(Color{1, 1, 1, 1}, 2);
    light->cast_shadow_       = true;
    light->position_.Set(1, 5, 1);

    /*
     * Author duplicate vertices across copies so the full opaque batch warrants an
     * alternate index buffer. The two poses share base positions and separate when
     * morphed, so welding based only on the base position changes the shadow.
     */
    constexpr std::size_t      kCopies = 8;
    const auto                 base    = Geometry::Box(0.25f, 0.3f, 0.23f);
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    MorphTarget                shift;
    for (std::size_t copy = 0; copy < kCopies; ++copy) {
        const auto offset = static_cast<std::uint32_t>(vertices.size());
        const Vec3 delta  = copy % 2 ? Vec3{-0.18f, 0, -0.12f} : Vec3{0.18f, 0, 0.12f};
        vertices.insert(vertices.end(), base->Vertices().begin(), base->Vertices().end());
        shift.positions_.insert(shift.positions_.end(), base->Vertices().size(), delta);

        /*
         * Keep the authored winding and reference each copy's own positional deltas.
         */
        for (const auto index : base->Indices()) {
            indices.push_back(offset + index);
        }
    }
    const auto geometry = std::make_shared<const Geometry>(
        std::move(vertices), std::move(indices), std::vector<SkinVertex>{}, std::vector{shift});
    Expect(
        Detail::MakeShadowIndices(*geometry).size() == geometry->Indices().size(),
        "Native opaque shadow batches must exercise the alternate index stream");
    constexpr std::size_t kCount = 104;
    const auto batch = scene.CreateChild<InstancedMesh>(geometry, MeshStandardMaterial{}, kCount);
    const auto reference = scene.CreateChild<Group>();
    batch->cast_shadow_  = true;
    reference->visible_  = false;
    for (std::size_t index = 0; index < kCount; ++index) {
        /*
         * Both winding runs exceed one 48-instance block. The first slot is rigid so the
         * batch's delta binding must work even if the leading caster has no Morph records.
         */
        auto matrix = batch->GetMatrixAt(index);
        matrix[0]   = index < kCount / 2 ? 1 : -1;
        matrix[12]  = (static_cast<float>(index % 13) - 6) * 0.33f;
        matrix[13]  = 1;
        matrix[14]  = (static_cast<float>(index / 13) - 3.5f) * 0.49f;
        batch->SetMatrixAt(index, matrix);
        const auto control    = reference->CreateChild<Mesh>(geometry, MeshStandardMaterial{});
        control->cast_shadow_ = true;
        control->matrix_      = matrix;
        if (index % 5 != 0) {
            const auto weight = static_cast<float>(index) / kCount;
            batch->SetMorphAt(index, std::array{weight});
            control->SetMorphWeight(0, weight);
        }
    }

    /*
     * Both near planes hide the casters. Distinct fitted projections must retain their own
     * batch offsets through two shadow passes in the same submission.
     */
    OrthographicCamera camera{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    camera.position_.Set(0, 6, 0);
    OrthographicCamera shifted{-2.5f, 2.5f, 2.5f, -2.5f, 5.5f, 20};
    shifted.position_.Set(0.25f, 6, 0);
    shifted.LookAt(0.25f, 0, 0);
    ViewGroup root;
    root.Add(SceneView{scene, camera}).SetBounds({0, 0, 128, 128});
    root.Add(SceneView{scene, shifted}).SetBounds({128, 0, 128, 128});
    const auto render    = [&] { return renderer.RenderToImage(root, {256, 128}); };
    const auto instanced = render();
    batch->visible_      = false;
    const auto clear     = render();
    reference->visible_  = true;
    Expect(
        ShadowDifference(clear, instanced) > 500 && render().pixels_ == instanced.pixels_,
        "Opaque shadow batches changed an individual caster silhouette or lost its depth");

    /*
     * Restrict the same GPU geometry to the first pose group. The original indices are
     * still required even after the full-range draw populated the alternate index cache.
     */
    geometry->SetDrawRange(0, static_cast<std::uint32_t>(base->Indices().size()));
    const auto partialReference = render();
    reference->visible_         = false;
    batch->visible_             = true;
    Expect(
        ShadowDifference(instanced, partialReference) > 50 &&
            render().pixels_ == partialReference.pixels_,
        "A partial shadow batch must use the authored index range");

    /*
     * Restoring the full range must reuse the alternate stream with the original poses.
     */
    geometry->SetDrawRange(0);
    Expect(
        render().pixels_ == instanced.pixels_,
        "Restoring a full shadow batch changed the original silhouette");
    return instanced;
}

/**
 * @brief Preserve signed positions, distinct Morph silhouettes, and complete triangle winding.
 */
void VerifyShadowIndices() {
    using namespace XOS::Nerion;

    // Four forms of the first corner share almost all input bits. Each copy has its own
    // indices, making accidental welding visible even after triangle order changes.
    constexpr unsigned         kCopies = 128;
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    MorphTarget                deformation;
    for (unsigned copy = 0; copy < kCopies; ++copy) {
        const float x     = (copy & 2) ? -0.0f : 0.0f;
        const auto  first = static_cast<std::uint32_t>(vertices.size());
        vertices.push_back({
            .position_ = {x, 0, 0}
        });
        vertices.push_back({
            .position_ = {1, 0, 0}
        });
        vertices.push_back({
            .position_ = {0, 1, 0}
        });
        indices.insert(indices.end(), {first, first + 1, first + 2});
        deformation.positions_.insert(
            deformation.positions_.end(),
            {
                {float(copy & 1), 0, 0},
                {},
                {}
        });
    }

    std::vector<MorphTarget> targets;
    targets.push_back(std::move(deformation));
    const auto geometry = std::make_shared<Geometry>(
        std::move(vertices), std::move(indices), std::vector<SkinVertex>{}, std::move(targets));
    const auto optimized = Detail::MakeShadowIndices(*geometry);
    Expect(optimized.size() == kCopies * 3, "Expected a complete reordered index stream");

    // Sharing a base position is insufficient when two vertices can deform differently.
    const auto              positions = geometry->Vertices();
    const auto              morphs    = geometry->MorphTargets();
    const auto&             deltas    = morphs.front().positions_;
    std::array<unsigned, 4> hits{};
    for (std::size_t i = 0; i < optimized.size(); i += 3) {
        const auto corner = optimized[i];
        Expect(
            positions[optimized[i + 1]].position_.x_ == 1 &&
                positions[optimized[i + 2]].position_.y_ == 1,
            "The shadow index stream changed triangle winding");
        Expect(
            corner < 12 && optimized[i + 1] == 1 && optimized[i + 2] == 2,
            "Identical position streams should share their first vertex");
        const auto variant = 2 * unsigned(std::signbit(positions[corner].position_.x_)) +
                             unsigned(deltas[corner].x_ != 0);
        ++hits[variant];
    }
    for (const auto count : hits) {
        Expect(count == kCopies / hits.size(), "Shadow welding changed a source position or Morph");
    }
    Detail::Draw draw{.geometry_ = geometry};
    Expect(Detail::CanUseShadowIndices(draw), "A complete opaque triangle range can be reordered");
    draw.range_ = {3, kCopies * 3 - 3};
    Expect(!Detail::CanUseShadowIndices(draw), "A partial triangle range must keep its order");
}

/**
 * @brief Check dirty records at opposite ends of a batch large enough for worker packing.
 */
void VerifyCompactPlacementEdits() {
    using namespace XOS::Nerion;
    using namespace XOS::Nerion::Detail;

    /*
     * Editing one clip column and one tint in different work ranges must yield
     * a single interval covering both without counting unchanged records as writes.
     */
    constexpr std::size_t  kCount = 4097;
    constexpr std::size_t  kFirst = 3;
    constexpr std::size_t  kLast  = kCount - 3;
    const Draw             prototype{.transform_ = Matrix{1}, .model_ = Matrix{1}};
    std::vector<Draw>      draws(kCount, prototype);
    std::vector<std::byte> records(kCount * sizeof(CompactRasterInstance));
    const auto             initial = PackCompactRasterInstanceBatch(draws, records, {}, 0);
    Expect(
        initial.written_bytes_ == records.size() && initial.end_changed_ == kCount,
        "The compact packer did not initialize the full native stream");
    draws[kFirst].transform_[3].x  = 0.5f;
    draws[kLast].instance_tint_.x_ = 0.25f;
    const auto edited              = PackCompactRasterInstanceBatch(draws, records, {}, kCount);
    Expect(
        edited.written_bytes_ == 2 * sizeof(glm::vec4) && edited.first_changed_ == kFirst &&
            edited.end_changed_ == kLast + 1 && edited.first_clip_changed_ == kFirst &&
            edited.end_clip_changed_ == kFirst + 1 && edited.first_attribute_changed_ == kLast &&
            edited.end_attribute_changed_ == kLast + 1,
        "Compact packing lost the changed clip or tint interval");
    const auto stable = PackCompactRasterInstanceBatch(draws, records, {}, kCount);
    Expect(
        !stable.written_bytes_ && !stable.end_changed_,
        "Unchanged compact placements must leave the native stream untouched");
}

/**
 * @brief Verify tinted relative and absolute instance morphs, shadows, and the record limit.
 * @param renderer Native backend under test.
 * @return Four reference rows covering two geometry encodings and two visible prefixes.
 */
XOS::Nerion::Image TestInstanceMorphs(XOS::Nerion::Isolated& renderer) {
    TestSunShadowPlans();
    VerifyShadowIndices();
    VerifyCompactPlacementEdits();
    auto sheet = CaptureInstanceMorphs(renderer, false);
    const auto absolute = CaptureInstanceMorphs(renderer, true);
    sheet.size_.height_ += absolute.size_.height_;
    sheet.pixels_.insert(sheet.pixels_.end(), absolute.pixels_.begin(), absolute.pixels_.end());
    TestInstanceMorphTintCapacity(renderer);
    TestInstanceMorphShadows(renderer);
    static_cast<void>(TestOpaqueShadowInstances(renderer));
    std::cout << "Tinted instance morphs, native batching, pose capacity and shadow coverage passed\n";
    return sheet;
}

/**
 * @brief Verify explicit priorities, bounds sorting, stable ties and mixed transmission.
 * @param renderer Native renderer used for camera and material assertions.
 * @return Six matched WebGLRenderer scenes packed into one image.
 */
XOS::Nerion::Image TestRenderOrder(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{64, 48};
    constexpr PixelSize kSheet{3 * kCell.width_, 2 * kCell.height_};
    constexpr Color kRed{1, 0, 0, 1};
    constexpr Color kGreen{0, 1, 0, 1};
    constexpr Color kBlue{0, 0, 1, 1};
    const auto panel = Geometry::Plane(1.7f, 1.17f);
    const auto surface = [&](Color color, float z, float order, float opacity = 0.5f) {
        auto node = std::make_shared<Mesh>(panel, MeshBasicMaterial{color, {}, opacity});
        node->position_.Set(0.1f, 0, z);
        node->render_order_ = order;
        return node;
    };
    OrthographicCamera camera{-1.6f, 1.6f, 1.2f, -1.2f, 0.5f, 12};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Image sheet{kSheet, std::vector<std::uint8_t>(4 * kSheet.width_ * kSheet.height_)};
    const auto record = [&](int cell, const Scene& scene, std::optional<Pixel> expected) {
        const auto image = renderer.RenderToImage(SceneView{scene, camera}, kCell);
        if (expected) {
            ExpectPixel(image, 32, 24, *expected);
        }
        for (int y = 0; y < kCell.height_; ++y) {
            const int source = y * kCell.width_;
            const int target = (cell / 3 * kCell.height_ + y) * kSheet.width_ +
                               cell % 3 * kCell.width_;
            std::copy_n(image.pixels_.data() + 4 * source, 4 * kCell.width_,
                        sheet.pixels_.data() + 4 * target);
        }
        return image;
    };
    {
        // Explicit object priorities outrank camera distance within the blend queue.
        Scene scene;
        scene.Add(surface(kBlue, -0.4f, 1.5f));
        scene.Add(surface(kRed, 0.5f, -0.5f));
        record(0, scene, Pixel{64, 0, 128, 255});
    }
    {
        // The nearest visible Group supplies the priority, including a nested default zero.
        Scene scene;
        const auto outer = std::make_shared<Group>();
        const auto inner = std::make_shared<Group>();
        const auto excluded = std::make_shared<Group>();
        const auto middle = std::make_shared<Group>();
        outer->render_order_ = 3;
        excluded->render_order_ = -4;
        excluded->layers_.Set(1);
        middle->render_order_ = 1;
        inner->Add(surface(kGreen, 0.7f, 40));
        excluded->Add(surface(kRed, 0.8f, -20));
        middle->Add(surface(kBlue, -0.5f, -50));
        outer->Add(excluded);
        outer->Add(inner);
        scene.Add(outer);
        scene.Add(middle);
        record(1, scene, Pixel{128, 32, 64, 255});
    }
    {
        // A baked vertex offset can put the geometric center on the other side of a peer.
        Scene scene;
        std::vector<Vertex> vertices(panel->Vertices().begin(), panel->Vertices().end());
        for (auto& vertex : vertices) {
            vertex.position_.z_ = -1.5f;
        }
        const auto remote = std::make_shared<Mesh>(
            std::make_shared<const Geometry>(vertices,
                std::vector<std::uint32_t>(panel->Indices().begin(), panel->Indices().end())),
            MeshBasicMaterial{kBlue, {}, 0.5f});
        remote->position_.Set(0.1f, 0, 0.7f);
        scene.Add(surface(kRed, 0.2f, 0));
        scene.Add(remote);
        record(2, scene, Pixel{128, 0, 64, 255});
    }
    {
        // Insertion order can change when nodes are reparented. Equal depths use creation IDs.
        Scene scene;
        const auto yellow = surface({1, 1, 0, 1}, 0, 0);
        const auto blue = surface(kBlue, 0, 0);
        scene.Add(blue);
        scene.Add(yellow);
        record(3, scene, Pixel{64, 64, 128, 255});
    }
    {
        // An explicitly later opaque surface wins when both plane depths are identical.
        Scene scene;
        scene.Add(surface({1, 0.25f, 0, 1}, 0.3f, 3, 1));
        scene.Add(surface(kGreen, 0.3f, -2, 1));
        record(4, scene, Pixel{255, 64, 0, 255});
    }
    {
        Scene scene;
        const auto backdrop = std::make_shared<Mesh>(
            Geometry::Plane(2.83f, 1.86f), MeshBasicMaterial{{0.18f, 0.55f, 0.29f, 1}});
        backdrop->position_.z_ = -1;
        scene.Add(backdrop);
        MeshStandardMaterial glass;
        glass.transmission_ = 1;
        glass.ior_ = 1;
        glass.roughness_ = 0.035f;
        glass.color_ = {0.8f, 0.25f, 0.65f, 1};
        glass.opacity_ = 0.5f;
        const auto tint = std::make_shared<Mesh>(panel, glass);
        tint->position_.Set(0.1f, 0, 0.65f);
        tint->render_order_ = -8;
        glass.color_ = {1, 1, 1, 1};
        glass.opacity_ = 1;
        const auto neutral = std::make_shared<Mesh>(Geometry::Plane(0.83f, 1.17f), glass);
        neutral->position_.Set(-0.34f, 0, 0.1f);
        scene.Add(surface({0.68f, 0.2f, 0.32f, 1}, 0.35f, -100, 0.4f));
        scene.Add(neutral);
        scene.Add(tint);
        // The neutral glass is submitted after the blended glass. The ordinary alpha layer
        // remains last even with a lower explicit priority and a greater eye depth.
        const auto image = record(5, scene, std::nullopt);
        Expect(ReadPixel(image, 28, 24)[1] > ReadPixel(image, 42, 24)[1] + 10,
               "Blended and unblended glass did not retain their own submission order");
    }
    return sheet;
}

/**
 * @brief Capture five blend modes over opaque and translucent scene backdrops.
 * @param renderer Backend used for RGBA readback.
 * @return The same top-down swatch grid drawn by the Three.js reference.
 */
XOS::Nerion::Image TestMaterialBlending(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr std::array kModes{MaterialBlendMode::NONE, MaterialBlendMode::NORMAL,
        MaterialBlendMode::ADDITIVE, MaterialBlendMode::SUBTRACTIVE, MaterialBlendMode::MULTIPLY};
    constexpr std::array<Pixel, 5> kOpaque{{
        {64, 32, 96, 128}, {96, 96, 143, 255}, {128, 159, 191, 255},
        {48, 112, 60, 255}, {48, 80, 84, 255},
    }};
    constexpr std::array<Pixel, 5> kTranslucent{{
        {64, 32, 96, 128}, {80, 64, 120, 191}, {96, 96, 143, 255},
        {24, 56, 30, 128}, {24, 40, 42, 128},
    }};
    constexpr PixelSize kExtent{200, 80};
    Scene scene;
    const auto background = Geometry::Plane(0.9f, 0.9f);
    const auto foreground = Geometry::Plane(0.7f, 0.7f);
    for (std::size_t column = 0; column < kModes.size(); ++column) {
        for (const bool translucent : {false, true}) {
            const float x = static_cast<float>(column) - 2;
            const float y = translucent ? -0.5f : 0.5f;
            auto base = std::make_shared<Mesh>(background,
                MeshBasicMaterial{{0.25f, 0.5f, 0.375f, 1}, {}, translucent ? 0.5f : 1.0f, translucent});
            auto front = std::make_shared<Mesh>(foreground,
                MeshBasicMaterial{{0.5f, 0.25f, 0.75f, 1}, {}, 0.5f, true});
            front->material_.blending_ = kModes[column];
            base->position_.Set(x, y, 0);
            front->position_.Set(x, y, 0.5f);
            scene.Add(base);
            scene.Add(front);
        }
    }
    OrthographicCamera camera{-2.5f, 2.5f, 1, -1, 0.1f, 10};
    camera.position_.Set(0, 0, 4);
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);
    auto image = renderer.RenderToImage(SceneView{scene, camera}, kExtent);
    for (int i = 0; i < int(kModes.size()); ++i) {
        ExpectPixel(image, 20 + 40 * i, 20, kOpaque[i], 2);
        ExpectPixel(image, 20 + 40 * i, 60, kTranslucent[i], 2);
    }
    ExpectPixel(image, 0, 0, {0, 0, 0, 0});

    // Lit and unlit pipelines have independent caches. A normal material shows the quad's +Z.
    Scene lit;
    MeshNormalMaterial material;
    material.opacity_ = 0.5f;
    material.blending_ = MaterialBlendMode::ADDITIVE;
    auto normal = std::make_shared<Mesh>(foreground, material);
    lit.Add(normal);
    const SceneView litView{lit, camera};
    ExpectPixel(renderer.RenderToImage(litView, kExtent), 100, 40, {64, 64, 128, 128}, 1);
    normal->material_.blending_ = MaterialBlendMode::MULTIPLY;
    ExpectPixel(renderer.RenderToImage(litView, kExtent), 100, 40, {0, 0, 0, 0}, 1);
    renderer.SetTransparentBackground(false);
    return image;
}

/**
 * @brief Verify separate RGB and alpha equations, constants and factor fallback.
 * @param renderer Backend used for RGBA readback.
 * @return Eight render-target swatches shared with the Three.js fixture.
 */
XOS::Nerion::Image TestCustomBlending(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    using Factor = MaterialBlendFactor;
    using Equation = MaterialBlendEquation;
    constexpr PixelSize kExtent{256, 128};
    constexpr Color kBackdrop{0.25f, 0.5f, 0.375f, 1}, kForeground{0.5f, 0.25f, 0.75f, 1};
    const auto backdrop   = Geometry::Plane(1.75f, 1.75f);
    const auto foreground = Geometry::Plane(1.25f, 1.25f);
    const std::array<MaterialCustomBlend, 8> styles{{
        {Factor::ONE, Factor::ONE, Equation::SUBTRACT, {}, {}, Equation::MAX},
        {Factor::ONE, Factor::ONE, Equation::REVERSE_SUBTRACT, Factor::ONE, Factor::ZERO,
         Equation::SUBTRACT},
        {Factor::ZERO, Factor::ZERO, Equation::MIN},
        {Factor::ZERO, Factor::ZERO, Equation::MAX, {}, {}, Equation::MIN},
        {Factor::CONSTANT_COLOR, Factor::ONE_MINUS_CONSTANT_COLOR, Equation::ADD,
         {}, {}, {}, {0.25f, 0.5f, 0.75f, 0.5f}},
        {Factor::CONSTANT_COLOR, Factor::ONE_MINUS_CONSTANT_COLOR, Equation::ADD,
         {}, {}, {}, {0.75f, 0.25f, 0.5f, 0.25f}},
        {Factor::CONSTANT_ALPHA, Factor::ONE_MINUS_CONSTANT_ALPHA, Equation::ADD,
         {}, {}, {}, {0.125f, 0.25f, 0.5f, 0.75f}},
        {Factor::SOURCE_ALPHA_SATURATE, Factor::DESTINATION_ALPHA, Equation::ADD,
         {}, Factor::ZERO},
    }};
    const std::array<float, 8> opacity{0.5f, 0.5f, 0.25f, 0.75f, 0.5f, 0.5f, 0.5f, 0.75f};
    constexpr std::array<Pixel, 8> kExpected{{
        {32, 0, 48, 128}, {0, 32, 0, 128}, {32, 16, 48, 64}, {96, 64, 143, 128},
        {40, 48, 84, 128}, {56, 56, 72, 128}, {56, 40, 84, 128}, {64, 56, 96, 191},
    }};
    Scene                                    scene;
    std::array<std::shared_ptr<Mesh>, styles.size()> overlays;
    for (std::size_t index = 0; index < styles.size(); ++index) {
        const auto x = float(2 * int(index % 4) - 3);
        const auto y = index < 4 ? 1.0f : -1.0f;
        auto base  = std::make_shared<Mesh>(backdrop, MeshBasicMaterial{kBackdrop, {}, 0.5f, true});
        auto front = std::make_shared<Mesh>(
            foreground, MeshBasicMaterial{kForeground, {}, opacity[index], true});
        base->position_.Set(x, y, 0);
        front->position_.Set(x, y, 0.5f);
        front->render_order_           = 1;
        front->material_.blending_     = MaterialBlendMode::CUSTOM;
        front->material_.custom_blend_ = styles[index];
        overlays[index]                = front;
        scene.Add(base);
        scene.Add(front);
    }
    OrthographicCamera camera{-4, 4, 2, -2, 0.5f, 12};
    camera.position_.z_ = 4;
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const SceneView view{scene, camera};
    const auto      verify = [&](const Image& image) {
        for (int index = 0; index < int(kExpected.size()); ++index) {
            ExpectPixel(image, 32 + 64 * (index % 4), 32 + 64 * (index / 4), kExpected[index], 2);
        }
    };
    const auto image = renderer.RenderToImage(view, kExtent);
    verify(image);
    scene.SetMsaaSamples(4);
    verify(renderer.RenderToImage(view, kExtent));
    /*
     * A single RGB operation consumes both an independent color and scalar alpha constant.
     * Use different coverage factors to expose accidental reuse of the RGB constant in alpha.
     */
    constexpr Color kMixedConstant{0.125f, 0.25f, 0.5f, 0.75f};
    overlays[4]->material_.custom_blend_ = {
        Factor::CONSTANT_COLOR,
        Factor::ONE_MINUS_CONSTANT_ALPHA,
        Equation::ADD,
        Factor::CONSTANT_ALPHA,
        Factor::ZERO,
        {},
        kMixedConstant};
    overlays[5]->material_.custom_blend_ = {
        Factor::CONSTANT_ALPHA,
        Factor::ONE_MINUS_CONSTANT_COLOR,
        Equation::ADD,
        Factor::ZERO,
        Factor::ONE_MINUS_CONSTANT_ALPHA,
        {},
        kMixedConstant};
    for (const auto samples : {1u, 4u}) {
        scene.SetMsaaSamples(samples);
        const auto mixed = renderer.RenderToImage(view, kExtent);
        ExpectPixel(mixed, 32, 96, {16, 24, 60, 96}, 2);
        ExpectPixel(mixed, 96, 96, {76, 72, 96, 32}, 2);
    }
    renderer.SetTransparentBackground(false);
    std::cout << "Custom material blend factors, RGBA constants, inherited alpha and MSAA passed\n";
    return image;
}

/**
 * @brief Capture all camera depth functions against closer, equal, and farther fragments.
 * @param renderer Selected backend for RGBA readback.
 * @return Depth-test swatches shared with Three.js r187.
 */
XOS::Nerion::Image TestDepthFunctions(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr std::array kFunctions{DepthFunction::NEVER, DepthFunction::LESS, DepthFunction::EQUAL,
        DepthFunction::LESS_EQUAL, DepthFunction::GREATER, DepthFunction::NOT_EQUAL,
        DepthFunction::GREATER_EQUAL, DepthFunction::ALWAYS};
    constexpr std::array kPasses{
        0b10101010u, // Nearer fragments pass less, less-equal, not-equal, and always.
        0b11001100u, // Equal fragments pass equal, less-equal, greater-equal, and always.
        0b11110000u, // Farther fragments pass greater, not-equal, greater-equal, and always.
    };
    constexpr PixelSize kExtent{256, 160};
    // Use pixel-aligned edges so coverage rounding cannot obscure depth differences.
    const auto panel = Geometry::Plane(0.875f, 0.875f);
    const auto overlay = Geometry::Plane(0.75f, 0.75f);
    const auto probe = Geometry::Plane(0.5f, 0.5f);
    constexpr Color kBlue{0, 0, 1, 1};
    constexpr Color kGreen{0, 1, 0, 1};
    constexpr Color kRed{1, 0, 0, 1};
    const auto mesh = [](const std::shared_ptr<const Geometry>& geometry, Color color,
                         float x, float y, float z, float order) {
        auto surface = std::make_shared<Mesh>(geometry, MeshBasicMaterial{color});
        surface->position_.Set(x, y, z);
        surface->render_order_ = order;
        return surface;
    };

    Scene scene;
    for (std::size_t column = 0; column < kFunctions.size(); ++column) {
        for (int row = 0; row < 5; ++row) {
            const float x = float(column) - 3.5f;
            const float y = 2.0f - float(row);
            scene.Add(mesh(panel, kBlue, x, y, 0, 0));
            auto green = mesh(overlay, kGreen, x, y, float(std::max(1 - row, -1)), 1);
            green->material_.depth_test_ = row != 3;
            green->material_.depth_write_override_ = true;
            green->material_.depth_func_ = kFunctions[column];
            scene.Add(green);
            if (row >= 3) {
                // This probe passes only after the farther green fragment changed stored depth.
                auto red = mesh(probe, kRed, x, y, -0.5f, 2);
                red->material_.depth_func_ = DepthFunction::LESS;
                scene.Add(red);
            }
        }
    }
    OrthographicCamera camera{-4, 4, 2.5f, -2.5f, 0.5f, 12};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, kExtent);
    for (int column = 0; column < int(kFunctions.size()); ++column) {
        const auto bit = 1u << unsigned(column);
        constexpr Pixel kBluePixel{0, 0, 255, 255};
        constexpr Pixel kGreenPixel{0, 255, 0, 255};
        constexpr Pixel kRedPixel{255, 0, 0, 255};
        for (int row = 0; row < 3; ++row) {
            ExpectPixel(image, 16 + 32 * column, 16 + 32 * row,
                        kPasses[row] & bit ? kGreenPixel : kBluePixel);
        }
        ExpectPixel(image, 16 + 32 * column, 112, kGreenPixel);
        ExpectPixel(image, 16 + 32 * column, 144,
                    kPasses.back() & bit ? kRedPixel : kBluePixel);
    }

    // Native instancing must retain the requested comparison when it batches two placements.
    Scene batched;
    batched.Add(mesh(Geometry::Plane(6, 3), kBlue, 0, 0, 0, 0));
    auto instances = std::make_shared<InstancedMesh>(overlay, MeshBasicMaterial{kGreen}, 2);
    instances->position_.z_ = -1;
    instances->render_order_ = 1;
    instances->material_.depth_func_ = DepthFunction::GREATER;
    for (std::size_t i = 0; i < 2; ++i) {
        auto matrix = instances->GetMatrixAt(i);
        matrix[12] = i == 0 ? -1 : 1;
        instances->SetMatrixAt(i, matrix);
    }
    batched.Add(instances);
    const auto batch = renderer.RenderToImage(SceneView{batched, camera}, kExtent);
    ExpectPixel(batch, 96, 80, {0, 255, 0, 255});
    ExpectPixel(batch, 160, 80, {0, 255, 0, 255});
    /*
     * Reuse the same geometry, material and target across both conventions.
     * A stale depth attachment, comparison key or instance projection changes
     * the visible green probes when switching in either direction.
     */
    PerspectiveCamera perspective{60, 0.5f, 10000};
    perspective.position_.z_ = 4;
    batched.SetMsaaSamples(1);
    renderer.SetOutputTransform(OutputTransform::DisplaySrgb());
    const auto forward = renderer.RenderToImage(batched, perspective, kExtent);
    ExpectPixel(forward, 100, 80, {0, 255, 0, 255});
    batched.prefer_reversed_depth_ = true;
    const auto reversed = renderer.RenderToImage(batched, perspective, kExtent);
    Expect(reversed.pixels_ == forward.pixels_, "Reverse depth changed instance visibility");
    batched.prefer_reversed_depth_ = false;
    Expect(renderer.RenderToImage(batched, perspective, kExtent).pixels_ == forward.pixels_,
           "Forward depth state was not restored");

    /*
     * These distant planes collapse to the same forward float depth.
     * Drawing the farther one last must still leave the nearer one visible.
     */
    Scene distant;
    distant.SetMsaaSamples(1);
    distant.prefer_reversed_depth_ = true;
    const auto plane = Geometry::Plane(500, 500);
    distant.Add(mesh(plane, kRed, 0, 0, -3000, 0));
    distant.Add(mesh(plane, kGreen, 0, 0, -3000.01f, 1));
    ExpectPixel(renderer.RenderToImage(distant, perspective, kExtent), 128, 80, {255, 0, 0, 255});
    renderer.SetOutputTransform({});
    std::cout << "Eight depth comparisons, disabled depth, writes and instanced depth passed\n";
    return image;
}

/**
 * @brief Verify that camera color writes can be masked independently of depth and blending.
 * @param renderer Backend used for RGBA readback.
 * @return Pixel-aligned swatches using the same materials and order as Three.js r187.
 */
XOS::Nerion::Image TestColorWrite(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kExtent{256, 128};
    constexpr Color     kBlue{0, 0, 1, 1}, kRed{1, 0, 0, 1}, kGreen{0, 1, 0, 1};
    const auto          panel = Geometry::Plane(1.75f, 1.75f);
    const auto          mask  = Geometry::Plane(1.5f, 1.5f);
    const auto          probe = Geometry::Plane(1.0f, 1.0f);
    Scene scene;

    // Use one camera and explicit draw order so consecutive cells can switch native state.
    const auto place = [&](const std::shared_ptr<const Geometry>& geometry,
                           const MeshMaterial& material, float x, float y, float z, float order) {
        auto node = std::make_shared<Mesh>(geometry, material);
        node->position_.Set(x, y, z);
        node->render_order_ = order;
        scene.Add(node);
        return node;
    };
    for (int column = 0; column < 4; ++column) {
        const float x = float(2 * column - 3);
        place(panel, MeshBasicMaterial{kBlue}, x, 1, 0, 0);
        const auto masked = place(mask, MeshBasicMaterial{kRed}, x, 1, 1, 1);
        masked->material_.color_write_          = false;
        masked->material_.depth_write_override_ = column != 1;
        masked->material_.depth_test_           = column != 2;
        masked->material_.depth_func_           = column == 3 ? DepthFunction::NEVER
                                                              : DepthFunction::LESS_EQUAL;
        place(probe, MeshBasicMaterial{kGreen}, x, 1, 0.5f, 2);
    }

    // Mask an additive draw over empty and translucent color while letting its depth block green.
    MeshMaterial additive{MeshBasicMaterial{kRed, {}, 0.5f, true}};
    additive.blending_             = MaterialBlendMode::ADDITIVE;
    additive.color_write_          = false;
    additive.depth_write_override_ = true;
    place(mask, additive, -3, -1, 1, 1);
    place(panel, MeshBasicMaterial{kBlue, {}, 0.5f, true}, -1, -1, 0, 0);
    place(mask, additive, -1, -1, 1, 1);
    place(probe, MeshBasicMaterial{kGreen, {}, 0.5f, true}, -1, -1, 0.5f, 2);

    // Keep a normally colored occluder beside a lit, alpha-tested color-masked surface.
    place(panel, MeshBasicMaterial{kBlue}, 1, -1, 0, 0);
    place(mask, MeshBasicMaterial{kRed}, 1, -1, 1, 1);
    place(probe, MeshBasicMaterial{kGreen}, 1, -1, 0.5f, 2);
    constexpr TextureSampling kNearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_ = TextureSampling::Filter::NEAREST};
    MeshStandardMaterial cutout;
    cutout.color_write_ = false;
    cutout.alpha_test_  = 0.5f;
    cutout.map_ = std::make_shared<const Texture>(Image{{2, 1}, {255, 255, 255, 0, 255, 255, 255, 255}},
                                                TextureColorSpace::LINEAR, kNearest);
    place(panel, MeshBasicMaterial{kBlue}, 3, -1, 0, 0);
    place(mask, cutout, 3, -1, 1, 1);
    place(probe, MeshBasicMaterial{kGreen}, 3, -1, 0.5f, 2);

    OrthographicCamera camera{-4, 4, 2, -2, 0.5f, 12};
    camera.position_.z_ = 4;
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, kExtent);
    ExpectPixel(image, 32, 32, {0, 0, 255, 255});
    for (int column = 1; column < 4; ++column) {
        ExpectPixel(image, 32 + 64 * column, 32, {0, 255, 0, 255});
        ExpectPixel(image, 51 + 64 * column, 32, {0, 0, 255, 255});
    }
    ExpectPixel(image, 32, 96, {0, 0, 0, 0});
    ExpectPixel(image, 96, 96, {0, 0, 128, 128}, 1);
    ExpectPixel(image, 160, 96, {255, 0, 0, 255});
    ExpectPixel(image, 216, 96, {0, 255, 0, 255});
    ExpectPixel(image, 232, 96, {0, 0, 255, 255});

    // The same write mask applies per sample before resolving a multisample target.
    scene.SetMsaaSamples(4);
    const auto resolved = renderer.RenderToImage(SceneView{scene, camera}, kExtent);
    ExpectPixel(resolved, 32, 32, {0, 0, 255, 255});
    ExpectPixel(resolved, 32, 96, {0, 0, 0, 0});
    ExpectPixel(resolved, 96, 96, {0, 0, 128, 128}, 1);
    ExpectPixel(resolved, 216, 96, {0, 255, 0, 255});
    ExpectPixel(resolved, 232, 96, {0, 0, 255, 255});

    // An instanced depth-only material keeps the render target clear at both placements.
    Scene batched;
    auto occluders = std::make_shared<InstancedMesh>(mask, MeshBasicMaterial{kRed}, 2);
    occluders->material_.color_write_ = false;
    occluders->position_.z_ = 1;
    for (std::size_t i = 0; i < 2; ++i) {
        auto matrix = occluders->GetMatrixAt(i);
        matrix[12] = i == 0 ? -1 : 1;
        occluders->SetMatrixAt(i, matrix);
    }
    batched.Add(occluders);
    auto behind = std::make_shared<Mesh>(Geometry::Plane(5, 1), MeshBasicMaterial{kGreen});
    behind->render_order_ = 1;
    batched.Add(behind);
    const auto batch = renderer.RenderToImage(SceneView{batched, camera}, kExtent);
    ExpectPixel(batch, 96, 64, {0, 0, 0, 0});
    ExpectPixel(batch, 160, 64, {0, 0, 0, 0});
    ExpectPixel(batch, 128, 64, {0, 255, 0, 255});

    renderer.SetTransparentBackground(false);
    std::cout << "Camera color writes, destination alpha, cutout depth and instancing passed\n";
    return image;
}

/**
 * @brief Compare native polygon bias for coplanar decals, slopes and later depth reads.
 * @param renderer Backend used for RGBA readback.
 * @return Pixel-aligned swatches shared with the Three.js WebGL fixture.
 */
XOS::Nerion::Image TestPolygonOffset(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kExtent{256, 192};
    constexpr Color     kBlue{0, 0, 1, 1}, kRed{1, 0, 0, 1}, kGreen{0, 1, 0, 1};
    constexpr Pixel     kBluePixel{0, 0, 255, 255}, kRedPixel{255, 0, 0, 255},
                        kGreenPixel{0, 255, 0, 255};
    const auto          flat  = Geometry::Plane(1.5f, 1.5f);
    const auto          probe = Geometry::Plane(1, 1);
    std::vector<Vertex> vertices(flat->Vertices().begin(), flat->Vertices().end());

    // Shear only depth so the sloped comparisons cover exactly the same pixels as flat ones.
    for (auto& vertex : vertices) {
        vertex.position_.z_ = 0.5f * vertex.position_.x_;
    }
    const auto slope = std::make_shared<const Geometry>(std::move(vertices),
        std::vector<std::uint32_t>(flat->Indices().begin(), flat->Indices().end()));
    Scene scene;
    const auto place = [&](const std::shared_ptr<const Geometry>& geometry,
                           Color color, float x, float y, float order) {
        auto node = std::make_shared<Mesh>(geometry, MeshBasicMaterial{color});
        node->position_.Set(x, y, 0);
        node->render_order_ = order;
        scene.Add(node);
        return node;
    };

    // Each row groups constant bias, slope-scaled bias, or a subsequent depth probe.
    constexpr std::array kFlatUnits{0.0f, -4.0f, 4.0f, -4.0f};
    constexpr std::array kSlopeFactor{0.0f, -2.0f, 2.0f, 2.0f};
    constexpr std::array kSlopeCompare{DepthFunction::LESS, DepthFunction::LESS,
                                      DepthFunction::LESS_EQUAL, DepthFunction::GREATER};
    for (int column = 0; column < 4; ++column) {
        const auto x = float(2 * column - 3);
        place(flat, kBlue, x, 2, 0);
        auto& decal = place(flat, kRed, x, 2, 1)->material_;
        decal.polygon_offset_       = column != 3;
        decal.polygon_offset_units_ = kFlatUnits[column];
        decal.depth_func_ = column == 2 ? DepthFunction::LESS_EQUAL : DepthFunction::LESS;

        place(slope, kBlue, x, 0, 0);
        auto& tilted = place(slope, kRed, x, 0, 1)->material_;
        tilted.polygon_offset_        = true;
        tilted.polygon_offset_factor_ = kSlopeFactor[column];
        tilted.depth_func_            = kSlopeCompare[column];

        place(flat, kBlue, x, -2, 0);
        auto& barrier = place(flat, kRed, x, -2, 1)->material_;
        barrier.polygon_offset_        = true;
        barrier.polygon_offset_units_  = -4;
        barrier.depth_write_override_  = column != 1;
        barrier.color_write_           = column != 2;
        barrier.depth_test_            = column != 3;
        place(probe, kGreen, x, -2, 2);
    }

    OrthographicCamera camera{-4, 4, 3, -3, 0.5f, 12};
    camera.position_.z_ = 4;
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    constexpr std::array kResults{
        kBluePixel, kRedPixel, kBluePixel, kBluePixel,
        kBluePixel, kRedPixel, kBluePixel, kRedPixel,
        kRedPixel, kGreenPixel, kBluePixel, kGreenPixel,
    };
    const auto verify = [&](const Image& image) {
        for (int index = 0; index < int(kResults.size()); ++index) {
            ExpectPixel(image, 32 + 64 * (index % 4), 32 + 64 * (index / 4), kResults[index]);
        }
    };
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, kExtent);
    verify(image);
    scene.SetMsaaSamples(4);
    verify(renderer.RenderToImage(SceneView{scene, camera}, kExtent));

    // Both batched placements use the authored offset over the same unbiased plane.
    Scene instanced;
    instanced.Add(std::make_shared<Mesh>(Geometry::Plane(5, 1.5f), MeshBasicMaterial{kBlue}));
    auto decals = std::make_shared<InstancedMesh>(flat, MeshBasicMaterial{kRed}, 2);
    decals->render_order_                    = 1;
    decals->material_.depth_func_            = DepthFunction::LESS;
    decals->material_.polygon_offset_        = true;
    decals->material_.polygon_offset_units_  = -4;
    for (std::size_t index = 0; index < 2; ++index) {
        auto matrix = decals->GetMatrixAt(index);
        matrix[12] = index == 0 ? -1 : 1;
        decals->SetMatrixAt(index, matrix);
    }
    instanced.Add(decals);
    const auto batch = renderer.RenderToImage(SceneView{instanced, camera}, kExtent);
    ExpectPixel(batch, 96, 96, kRedPixel);
    ExpectPixel(batch, 160, 96, kRedPixel);
    ExpectPixel(batch, 128, 96, kBluePixel);

    // Strokes and sprites are filled polygons, unlike a native line segment.
    Scene primitives;
    primitives.Add(std::make_shared<Mesh>(Geometry::Plane(6, 2.5f), MeshBasicMaterial{kBlue}));
    const std::array ends{PointVertex{{-2, 0.25f, 0}}, PointVertex{{-0.25f, 0.25f, 0}}};
    LineMaterial stroke;
    stroke.color_                = kRed;
    stroke.width_                = 8;
    stroke.depth_func_           = DepthFunction::LESS;
    stroke.polygon_offset_       = true;
    stroke.polygon_offset_units_ = 4;
    const auto wide = std::make_shared<Line2>(Line2::CreateGeometry(ends), stroke);
    wide->render_order_ = 1;
    primitives.Add(wide);

    const auto line = std::make_shared<Line>(
        std::make_shared<const Geometry>(PrimitiveTopology::LINE_SEGMENTS,
                                         std::vector<Vertex>{{{0.25f, 0.25f, 0}}, {{2, 0.25f, 0}}}),
        MeshBasicMaterial{kRed});
    line->render_order_                     = 1;
    line->material_.depth_func_             = DepthFunction::LESS;
    line->material_.polygon_offset_units_   = -4;
    primitives.Add(line);

    const auto sprite = std::make_shared<Sprite>();
    sprite->position_.y_                    = -0.5f;
    sprite->scale_.Set(0.5f, 0.5f, 1);
    sprite->render_order_                   = 1;
    sprite->material_.color_                = kRed;
    sprite->material_.depth_func_           = DepthFunction::LESS;
    sprite->material_.polygon_offset_       = true;
    sprite->material_.polygon_offset_units_ = 4;
    primitives.Add(sprite);

    const SceneView primitiveView{primitives, camera};
    const auto farther = renderer.RenderToImage(primitiveView, kExtent);
    ExpectPixel(farther, 96, 88, kBluePixel);
    ExpectPixel(farther, 128, 112, kBluePixel);
    wide->material_.polygon_offset_units_    = -4;
    sprite->material_.polygon_offset_units_  = -4;
    line->material_.polygon_offset_          = true;
    const auto nearer = renderer.RenderToImage(primitiveView, kExtent);
    ExpectPixel(nearer, 96, 88, kRedPixel);
    ExpectPixel(nearer, 128, 112, kRedPixel);
    for (int y = 86; y < 90; ++y) {
        for (int x = 136; x < 192; ++x) {
            ExpectPixel(nearer, x, y, ReadPixel(farther, x, y));
        }
    }

    std::cout << "Polygon offset, biased depth writes, instancing, MSAA and topology passed\n";
    return image;
}

/**
 * @brief Verify independent camera depth testing and writing in forward rendering.
 * @param renderer Native renderer under regression.
 * @return Four matched WebGLRenderer cases stacked vertically.
 */
XOS::Nerion::Image TestDepthControls(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{64, 48};
    constexpr Color     kRed{1, 0, 0, 1};
    constexpr Color     kGreen{0, 1, 0, 1};
    constexpr Color     kBlue{0, 0, 1, 1};
    // Keep the panel edges away from half-pixel ties across the native rasterizers.
    const auto panel = Geometry::Plane(1.7f, 1.17f);
    OrthographicCamera camera{-1.6f, 1.6f, 1.2f, -1.2f, 0.5f, 12};
    camera.position_.z_ = 5;
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});

    // In each independently cleared cell, give every object an explicit queue position.
    const auto mesh = [&](Color color, float z, float order, float opacity = 1.0f) {
        auto node = std::make_shared<Mesh>(panel, MeshBasicMaterial{color, {}, opacity});
        node->position_.z_  = z;
        node->render_order_ = order;
        return node;
    };
    Image sheet{{kCell.width_, 4 * kCell.height_}, {}};
    const auto record = [&](const Scene& scene, Pixel expected) {
        const auto frame = renderer.RenderToImage(SceneView{scene, camera}, kCell);
        ExpectPixel(frame, 32, 24, expected);
        sheet.pixels_.insert(sheet.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
    };
    {
        // A far overlay ignores previously written depth.
        Scene scene;
        const auto overlay = mesh(kRed, -0.5f, 1);
        overlay->material_.depth_test_ = false;
        scene.Add(mesh(kBlue, 0, 0));
        scene.Add(overlay);
        record(scene, {255, 0, 0, 255});
    }
    {
        // Disabled testing suppresses even an explicitly requested write. The next tested
        // draw falls between the untested foreground overlay and the farther depth writer.
        Scene scene;
        const auto overlay = mesh(kRed, 0.8f, 1);
        overlay->material_.depth_test_           = false;
        overlay->material_.depth_write_override_ = true;
        scene.Add(mesh(kBlue, 0, 0));
        scene.Add(overlay);
        scene.Add(mesh(kGreen, 0.4f, 2));
        record(scene, {0, 255, 0, 255});
    }
    {
        // An opaque surface can compare depth without blocking later draws.
        Scene scene;
        const auto readOnly = mesh(kRed, 0.8f, 1);
        readOnly->material_.depth_write_override_ = false;
        const auto behind = mesh(kGreen, 0.4f, 2);
        behind->scale_.x_ = 0.5f;
        scene.Add(mesh(kBlue, 0, 0));
        scene.Add(readOnly);
        scene.Add(behind);
        record(scene, {0, 255, 0, 255});
    }
    {
        // An earlier blended layer can establish depth for the rest of its queue.
        Scene scene;
        const auto glass = mesh(kRed, 0.8f, 1, 0.5f);
        glass->material_.depth_write_override_ = true;
        scene.Add(mesh(kBlue, 0, 0));
        scene.Add(glass);
        scene.Add(mesh(kGreen, 0.4f, 2, 0.5f));
        record(scene, {128, 0, 128, 255});
    }
    {
        // Each specialized path uses a different native pipeline. A common blocker hides
        // them all until the corresponding public material stops testing depth.
        Scene scene;
        scene.Add(mesh(kBlue, 0, 0));
        const auto wire = mesh(kRed, -0.5f, 1);
        wire->material_.wireframe_ = true;
        wire->scale_.Set(0.8f, 0.8f, 1);
        const auto sprite = std::make_shared<Sprite>();
        sprite->position_.Set(-0.35f, 0.26f, -0.5f);
        sprite->scale_.Set(0.23f, 0.23f, 1);
        sprite->material_.color_ = kRed;
        const auto line = std::make_shared<Line>(
            std::make_shared<const Geometry>(PrimitiveTopology::LINE_SEGMENTS,
                std::vector<Vertex>{{{-0.6f, -0.2f, -0.5f}}, {{-0.15f, -0.2f, -0.5f}}}),
            MeshBasicMaterial{kGreen});
        line->render_order_ = 2;
        const std::array strokeEnds{PointVertex{{0.15f, -0.22f, -0.5f}},
                                    PointVertex{{0.6f, -0.22f, -0.5f}}};
        LineMaterial strokeStyle;
        strokeStyle.width_ = 4;
        strokeStyle.color_ = kGreen;
        const auto stroke = std::make_shared<Line2>(Line2::CreateGeometry(strokeEnds), strokeStyle);
        stroke->render_order_ = 3;
        const auto dots = std::make_shared<Points>(
            std::make_shared<const Geometry>(std::vector<PointVertex>{{{0.35f, 0.26f, -0.5f}}}));
        dots->material_.size_             = 5;
        dots->material_.size_attenuation_ = false;
        dots->material_.color_            = kGreen;
        dots->render_order_               = 4;
        for (const auto& object : std::array<std::shared_ptr<Object3D>, 5>{
                 wire, sprite, line, stroke, dots}) {
            scene.Add(object);
        }
        const SceneView view{scene, camera};
        const auto blocked = renderer.RenderToImage(view, kCell);
        for (std::size_t i = 0; i < blocked.pixels_.size(); i += 4) {
            Expect(!blocked.pixels_[i] && !blocked.pixels_[i + 1],
                   "A depth-tested primitive escaped the foreground blocker");
        }
        wire->material_.depth_test_   = false;
        sprite->material_.depth_test_ = false;
        line->material_.depth_test_   = false;
        stroke->material_.depth_test_ = false;
        dots->material_.depth_test_   = false;
        const auto visible = renderer.RenderToImage(view, kCell);
        ExpectPixel(visible, 25, 19, {255, 0, 0, 255});
        ExpectPixel(visible, 39, 19, {0, 255, 0, 255});
        ExpectPixel(visible, 39, 28, {0, 255, 0, 255});
        // Line rasterization can assign a pixel-aligned horizontal edge to either adjacent row.
        Expect(ReadPixel(visible, 25, 27)[1] || ReadPixel(visible, 25, 28)[1],
               "A native line with disabled depth test remained hidden");
        // Search away from the red sprite to independently detect the wireframe.
        bool visibleWire = false;
        for (int y = 13; y < 36; ++y) {
            for (int x = 30; x < 47; ++x) {
                visibleWire = visibleWire || ReadPixel(visible, x, y)[0] == 255;
            }
        }
        Expect(visibleWire, "A wireframe with disabled depth test remained hidden");

        // Each primitive now adds over blue. A pipeline that ignored the mode would replace it.
        wire->material_.blending_   = MaterialBlendMode::ADDITIVE;
        sprite->material_.blending_ = MaterialBlendMode::ADDITIVE;
        line->material_.blending_   = MaterialBlendMode::ADDITIVE;
        stroke->material_.blending_ = MaterialBlendMode::ADDITIVE;
        dots->material_.blending_   = MaterialBlendMode::ADDITIVE;
        const auto added = renderer.RenderToImage(view, kCell);
        ExpectPixel(added, 25, 19, {255, 0, 255, 255});
        ExpectPixel(added, 39, 19, {0, 255, 255, 255});
        ExpectPixel(added, 39, 28, {0, 255, 255, 255});
        const auto lineBlended = [](Pixel pixel) { return pixel[1] == 255 && pixel[2] == 255; };
        // The wireframe can cover the line's sample on drivers with different line edge rules.
        // Green identifies the line, and blue confirms the original background survived.
        Expect(lineBlended(ReadPixel(added, 25, 27)) || lineBlended(ReadPixel(added, 25, 28)),
               "A native line lost its additive blend state");
        bool additiveWire = false;
        for (int y = 13; y < 36; ++y) {
            for (int x = 30; x < 47; ++x) {
                additiveWire |= ReadPixel(added, x, y) == Pixel{255, 0, 255, 255};
            }
        }
        Expect(additiveWire, "A wireframe pipeline lost its additive blend state");

        // The same fixed-function state, authored explicitly, must match the additive preset.
        const auto useCustomAdditive = [](auto& material) {
            material.blending_ = MaterialBlendMode::CUSTOM;
            material.custom_blend_.source_rgb_ = MaterialBlendFactor::ONE;
            material.custom_blend_.destination_rgb_ = MaterialBlendFactor::ONE;
        };
        useCustomAdditive(wire->material_);
        useCustomAdditive(sprite->material_);
        useCustomAdditive(line->material_);
        useCustomAdditive(stroke->material_);
        useCustomAdditive(dots->material_);
        Expect(renderer.RenderToImage(view, kCell).pixels_ == added.pixels_,
               "A specialized primitive ignored its custom blend factors");

        // All five primitives start farther than the blue depth. Read it without modifying it.
        wire->material_.depth_write_override_ = false;
        sprite->material_.depth_write_override_ = false;
        line->depth_write_ = false;
        stroke->material_.depth_write_ = false;
        dots->material_.depth_write_ = false;
        const auto setCompare = [&](DepthFunction compare) {
            const auto apply = [compare](auto& material) {
                material.depth_test_ = true;
                material.depth_func_ = compare;
            };
            apply(wire->material_);
            apply(sprite->material_);
            apply(line->material_);
            apply(stroke->material_);
            apply(dots->material_);
        };
        setCompare(DepthFunction::GREATER);
        Expect(renderer.RenderToImage(view, kCell).pixels_ == added.pixels_,
               "A specialized primitive did not pass its greater-than depth comparison");

        // Passing the depth test must not change the underlying color when masked.
        wire->material_.color_write_   = false;
        sprite->material_.color_write_ = false;
        line->material_.color_write_   = false;
        stroke->material_.color_write_ = false;
        dots->material_.color_write_   = false;
        Expect(renderer.RenderToImage(view, kCell).pixels_ == blocked.pixels_,
               "A specialized primitive ignored its color write mask");
        wire->material_.color_write_   = true;
        sprite->material_.color_write_ = true;
        line->material_.color_write_   = true;
        stroke->material_.color_write_ = true;
        dots->material_.color_write_   = true;
        setCompare(DepthFunction::NEVER);
        Expect(renderer.RenderToImage(view, kCell).pixels_ == blocked.pixels_,
               "A specialized primitive passed its never depth comparison");
    }
    std::cout << "Camera depth testing, independent writes and primitive overlays passed\n";
    return sheet;
}

/**
 * @brief Verify back-then-front blending and the single-command override for double-sided shells.
 * @param renderer Native renderer under regression.
 * @return Six orthographic captures matched by the Three.js reference.
 */
XOS::Nerion::Image TestTransparentFaces(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{64, 48};
    constexpr Pixel kBoth{128, 0, 64, 255};
    constexpr Pixel kSingle{64, 0, 128, 255};
    constexpr Color kGreen{0, 1, 0, 1};

    // Give the two sides distinct colors and store the front first to expose single-pass order.
    const auto shell = [](bool indexed) {
        const std::array front{
            Vec3{-0.85f, -0.585f, 0.32f}, Vec3{0.85f, -0.585f, 0.32f},
            Vec3{0.85f, 0.585f, 0.32f}, Vec3{-0.85f, 0.585f, 0.32f}};
        const std::array<std::uint32_t, 12> order{0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6};
        std::vector<Vertex> vertices;
        std::vector<Color> colors;
        const auto append = [&](unsigned index) {
            const bool back = index >= 4;
            Vertex vertex;
            vertex.position_ = front[index % 4];
            vertex.normal_ = back ? Vec3{0, -0.6f, -0.8f} : Vec3{0, 0, 1};
            vertex.position_.z_ = back ? -0.32f : 0.32f;
            vertices.push_back(vertex);
            colors.push_back(back ? Color{0, 0, 1, 1} : Color{1, 0, 0, 1});
        };
        if (indexed) {
            for (unsigned index = 0; index < 8; ++index) {
                append(index);
            }
        } else {
            for (const auto index : order) {
                append(index);
            }
        }
        auto indices = indexed ? std::vector<std::uint32_t>(order.begin(), order.end())
                               : std::vector<std::uint32_t>{};
        return std::make_shared<const Geometry>(std::move(vertices), std::move(indices),
            std::vector<SkinVertex>{}, std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{}, std::move(colors));
    };

    MeshBasicMaterial blend{{1, 1, 1, 1}, {}, 0.5f};
    blend.transparent_ = true;
    const auto indexed = shell(true);
    const auto flat = shell(false);
    const auto panel = Geometry::Plane(1.7f, 1.17f);
    OrthographicCamera camera{-1.6f, 1.6f, 1.2f, -1.2f, 0.5f, 12};
    camera.position_.z_ = 5;
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Image sheet{{kCell.width_, 6 * kCell.height_}, {}};
    const auto capture = [&](const Scene& scene) {
        return renderer.RenderToImage(SceneView{scene, camera}, kCell);
    };
    const auto record = [&](const Scene& scene, Pixel expected, int x = 32) {
        const auto image = capture(scene);
        ExpectPixel(image, x, 24, expected);
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };

    {
        Scene scene;
        scene.Add(std::make_shared<Mesh>(flat, blend));
        record(scene, kBoth);
    }
    {
        Scene scene;
        const auto mesh = std::make_shared<Mesh>(indexed, blend);
        mesh->material_.force_single_pass_ = true;
        scene.Add(mesh);
        record(scene, kSingle);
    }
    {
        // A negative determinant flips winding without changing which local face blends last.
        Scene scene;
        const auto mesh = std::make_shared<Mesh>(indexed, blend);
        mesh->scale_.x_ = -1;
        scene.Add(mesh);
        record(scene, kBoth);
    }
    {
        // At the right of the image an opaque panel sits between the two sides of the shell.
        Scene scene;
        const auto blocker = std::make_shared<Mesh>(Geometry::Plane(0.72f, 1.6f),
                                                     MeshBasicMaterial{kGreen});
        blocker->position_.x_ = 0.47f;
        scene.Add(std::make_shared<Mesh>(indexed, blend));
        scene.Add(blocker);
        record(scene, {128, 128, 0, 255}, 40);
    }
    {
        Scene scene;
        auto overlay = std::make_shared<Mesh>(panel, MeshBasicMaterial{kGreen, {}, 0.5f, true});
        overlay->render_order_ = 1;
        scene.Add(overlay);
        scene.Add(std::make_shared<Mesh>(indexed, blend));
        record(scene, {64, 128, 32, 255});
    }
    {
        // Check shader-facing normals as well as raster coverage on the rear-only submission.
        Scene scene;
        MeshNormalMaterial norm;
        norm.double_sided_ = true;
        norm.transparent_  = true;
        norm.opacity_      = 0.5f;
        scene.Add(std::make_shared<Mesh>(indexed, norm));
        record(scene, {96, 115, 185, 255});
    }
    {
        Scene scene;
        const auto instanced = std::make_shared<InstancedMesh>(indexed, blend, 1);
        scene.Add(instanced);
        ExpectPixel(capture(scene), 32, 24, kBoth);
        const auto split = renderer.LastMeshInstanceStats();
        Expect(split.placements_ == 1 && split.draw_calls_ == 2,
               "Two face commands counted the same placement twice");
        instanced->material_.force_single_pass_ = true;
        ExpectPixel(capture(scene), 32, 24, kSingle);
        const auto single = renderer.LastMeshInstanceStats();
        Expect(single.placements_ == 1 && single.draw_calls_ == 1,
               "Single-pass transparency still issued a second native command");
    }
    {
        // Exercise transparent PBR geometry in the transmission queue over a neutral backdrop.
        // Tint is evaluated separately on the two shell faces even though they share one material.
        Scene scene;
        scene.transmission_backfaces_enabled_ = false;
        const auto back = std::make_shared<Mesh>(Geometry::Plane(2.65f, 1.9f),
                                                 MeshBasicMaterial{Color{1, 1, 1, 1}});
        back->position_.z_ = -0.8f;
        MeshStandardMaterial glass;
        glass.double_sided_  = true;
        glass.transmission_  = 1;
        glass.ior_           = 1;
        glass.roughness_     = 0.04f;
        glass.opacity_       = 0.5f;
        glass.transparent_   = true;
        const auto mesh = std::make_shared<Mesh>(indexed, glass);
        scene.Add(back);
        scene.Add(mesh);
        const auto layered = ReadPixel(capture(scene), 32, 24);
        mesh->material_.force_single_pass_ = true;
        const auto unsorted = ReadPixel(capture(scene), 32, 24);
        Expect(layered[0] > layered[2] + 35 && unsorted[2] > unsorted[0] + 35,
               "Transmission did not use the same ordered face policy");
    }
    std::cout << "Transparent faces, mirrored winding, normals, transmission and draw counts passed\n";
    return sheet;
}

/**
 * @brief Verify independent color and shadow face selection on all native backends.
 * @param renderer Native renderer used for the captures and instance command checks.
 * @return Six color and two shadow cases arranged in full-width rows.
 */
XOS::Nerion::Image TestMaterialSides(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{64, 48};
    constexpr Pixel     kBlack{0, 0, 0, 255};
    constexpr Pixel     kWhite{255, 255, 255, 255};
    constexpr Pixel     kRed{255, 0, 0, 255};
    constexpr Pixel     kBlue{0, 0, 255, 255};
    // The right panel's opposite winding and tilted normal expose face and shading regressions.
    std::vector<Vertex> vertices{
        {{-1.4f, -0.6f, 0}, {}, {0, 0, 1}}, {{-0.3f, -0.6f, 0}, {}, {0, 0, 1}},
        {{-0.3f,  0.6f, 0}, {}, {0, 0, 1}}, {{-1.4f,  0.6f, 0}, {}, {0, 0, 1}},
        {{ 0.3f, -0.6f, 0}, {}, {-0.6f, 0, -0.8f}}, {{1.4f, -0.6f, 0}, {}, {-0.6f, 0, -0.8f}},
        {{ 1.4f,  0.6f, 0}, {}, {-0.6f, 0, -0.8f}}, {{0.3f,  0.6f, 0}, {}, {-0.6f, 0, -0.8f}}};
    std::vector<Color> colors(8, Color{1, 0, 0, 1});
    std::fill(colors.begin() + 4, colors.end(), Color{0, 0, 1, 1});
    const auto panels = std::make_shared<const Geometry>(
        std::move(vertices), std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6},
        std::vector<SkinVertex>{}, std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{}, std::move(colors));

    OrthographicCamera camera{-1.6f, 1.6f, 1.2f, -1.2f, 0.5f, 12};
    camera.position_.z_ = 5;
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    Image sheet{{kCell.width_, 8 * kCell.height_}, {}};
    const auto capture = [&](const Scene& scene) {
        return renderer.RenderToImage(SceneView{scene, camera}, kCell);
    };
    const auto record = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    {
        Scene scene;
        const auto mesh = std::make_shared<Mesh>(panels, MeshBasicMaterial{});
        scene.Add(mesh);
        for (const auto side : {MaterialSide::FRONT, MaterialSide::BACK, MaterialSide::DOUBLE}) {
            mesh->material_.side_ = side;
            const auto image = capture(scene);
            ExpectPixel(image, 16, 24, side == MaterialSide::BACK ? kBlack : kRed);
            ExpectPixel(image, 48, 24, side == MaterialSide::FRONT ? kBlack : kBlue);
            record(image);
        }
        mesh->material_.side_ = MaterialSide::BACK;
        mesh->scale_.x_ = -1;
        const auto mirrored = capture(scene);
        ExpectPixel(mirrored, 16, 24, kBlue);
        ExpectPixel(mirrored, 48, 24, kBlack);
        record(mirrored);
    }
    {
        // BackFace shading must reverse the authored normal even when front geometry was culled.
        Scene scene;
        MeshNormalMaterial material;
        material.side_ = MaterialSide::BACK;
        const auto mesh = std::make_shared<Mesh>(panels, material);
        scene.Add(mesh);
        const auto image = capture(scene);
        ExpectPixel(image, 16, 24, kBlack);
        ExpectPixel(image, 48, 24, {204, 128, 230, 255});
        record(image);

        // A zero-amplitude map forces forward shading without changing the geometry. Compare
        // clipped, flat back faces against the untextured normal path without altering the sheet.
        material.flat_shaded_ = true;
        mesh->material_ = material;
        scene.SetClippingPlanes(std::array{ClippingPlane{{1, 0, 0}, -0.7f}});
        const auto flat = capture(scene);
        ExpectPixel(flat, 43, 24, kBlack);
        Expect(ReadPixel(flat, 54, 24) != kBlack, "Expected a visible clipped flat normal");
        material.displacement_scale_ = 0;
        material.displacement_map_ = std::make_shared<const Texture>(
            Image{{1, 1}, {255, 255, 255, 255}});
        mesh->material_ = material;
        Expect(flat.pixels_ == capture(scene).pixels_,
               "Normal-only shading changed clipped flat back faces");
    }
    {
        Scene scene;
        MeshBasicMaterial material;
        material.side_ = MaterialSide::BACK;
        const auto group = std::make_shared<InstancedMesh>(panels, material, 2);
        for (std::size_t index = 0; index < group->Count(); ++index) {
            auto model = group->GetMatrixAt(index);
            model[0] = model[5] = 0.4f;
            model[12] = index == 0 ? -0.72f : 0.72f;
            group->SetMatrixAt(index, model);
        }
        scene.Add(group);
        const auto image = capture(scene);
        ExpectPixel(image, 24, 24, kBlue);
        ExpectPixel(image, 53, 24, kBlue);
        const auto stats = renderer.LastMeshInstanceStats();
        Expect(stats.placements_ == 2 && stats.draw_calls_ == 1,
               "Back-face instances lost their shared native command");
        record(image);
    }
    {
        // A front-facing card is hidden from the camera by the material's BackSide policy.
        // Its implicit opposite shadow side still allows the same triangles into the atlas.
        renderer.SetClearColor({1, 1, 1, 1});
        Scene scene;
        scene.shadows_enabled_ = true;
        scene.shadow_map_size_ = 128;
        const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 1);
        light->position_.z_     = 4;
        light->cast_shadow_     = true;
        light->shadow_extent_   = 1.6f;
        light->shadow_.far_plane_ = 12;
        light->shadow_.radius_    = 0;
        light->shadow_source_angle_ = 0;
        const auto caster = std::make_shared<Mesh>(Geometry::Plane(1, 0.8f));
        caster->cast_shadow_          = true;
        caster->material_.side_       = MaterialSide::BACK;
        const auto receiver = std::make_shared<Mesh>(Geometry::Plane(3, 2.2f), ShadowMaterial{});
        receiver->position_.z_   = -1;
        receiver->receive_shadow_ = true;
        scene.Add(light);
        scene.Add(caster);
        scene.Add(receiver);
        const auto implicit = capture(scene);
        ExpectPixel(implicit, 32, 24, kBlack);
        ExpectPixel(implicit, 12, 24, kWhite);
        record(implicit);
        caster->material_.shadow_side_ = MaterialSide::BACK;
        const auto reversed = capture(scene);
        ExpectPixel(reversed, 32, 24, kWhite);
        record(reversed);
        caster->material_.shadow_side_ = MaterialSide::FRONT;
        caster->scale_.x_ = -1;
        ExpectPixel(capture(scene), 32, 24, kBlack);
        caster->material_.shadow_side_ = MaterialSide::DOUBLE;
        ExpectPixel(capture(scene), 32, 24, kBlack);
    }
    std::cout << "Material sides, mirrored normals, instancing and shadow overrides passed\n";
    return sheet;
}

/**
 * @brief Verify that the front surface refracts a captured rear surface through the same material.
 * @param renderer Native renderer under regression.
 * @return Three matched images covering front, rear and opaque depth interactions.
 */
XOS::Nerion::Image TestTransmissionBackfaces(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{64, 48};
    constexpr Pixel kRearTint{64, 128, 191, 255};
    constexpr Pixel kBlocker{128, 191, 255, 255};
    constexpr Pixel kWhite{255, 255, 255, 255};
    // Opposite winding separates the front and rear of one mesh. The front is neutral glass.
    std::vector<Vertex> vertices{
        {{-0.85f, -0.6f, 0.32f}, {}, {0, 0, 1}},
        {{ 0.85f, -0.6f, 0.32f}, {}, {0, 0, 1}},
        {{ 0.85f,  0.6f, 0.32f}, {}, {0, 0, 1}},
        {{-0.85f,  0.6f, 0.32f}, {}, {0, 0, 1}},
        {{-0.85f, -0.6f, -0.32f}, {}, {0, 0, -1}},
        {{ 0.85f, -0.6f, -0.32f}, {}, {0, 0, -1}},
        {{ 0.85f,  0.6f, -0.32f}, {}, {0, 0, -1}},
        {{-0.85f,  0.6f, -0.32f}, {}, {0, 0, -1}}};
    std::vector<Color> colors(8, Color{1, 1, 1, 1});
    std::fill(colors.begin() + 4, colors.end(), Color{0.25f, 0.5f, 0.75f, 1});
    auto geometry = std::make_shared<const Geometry>(
        std::move(vertices), std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6},
        std::vector<SkinVertex>{}, std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{}, std::move(colors));
    Scene scene;
    MeshStandardMaterial glass;
    glass.transmission_ = 1;
    glass.ior_          = 1;
    glass.roughness_    = 0.04f;
    glass.double_sided_ = true;
    const auto shell = std::make_shared<Mesh>(std::move(geometry), glass);
    scene.Add(shell);

    OrthographicCamera camera{-1.6f, 1.6f, 1.2f, -1.2f, 0.5f, 12};
    camera.position_.z_ = 5;
    renderer.SetClearColor({1, 1, 1, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.SetPostEffects({});
    const SceneView view{scene, camera};
    const auto capture = [&] { return renderer.RenderToImage(view, kCell); };
    Image sheet{{kCell.width_, 3 * kCell.height_}, {}};
    const auto record = [&](const Image& image) {
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    };
    const auto front = capture();
    ExpectPixel(front, 32, 24, kRearTint);
    record(front);

    // The single-sided material cannot contribute rear tint, and the Scene can opt out entirely.
    shell->material_.Standard()->double_sided_ = false;
    const auto single = capture();
    ExpectPixel(single, 32, 24, kWhite);
    record(single);
    shell->material_.Standard()->double_sided_ = true;
    scene.transmission_backfaces_enabled_     = false;
    ExpectPixel(capture(), 32, 24, kWhite);
    scene.transmission_backfaces_enabled_ = true;

    // Place an opaque object in front of the rear surface on the right half of the shell only.
    const auto blocker = std::make_shared<Mesh>(
        Geometry::Plane(0.6f, 1.6f), MeshBasicMaterial{Color{0.5f, 0.75f, 1, 1}});
    blocker->position_.x_ = 0.5f;
    scene.Add(blocker);
    const auto blocked = capture();
    ExpectPixel(blocked, 28, 24, kRearTint);
    ExpectPixel(blocked, 42, 24, kBlocker);
    record(blocked);

    // Both glass phases use the mirrored pattern and must reload matching opaque depth in HDR.
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_       = true;
    const auto multisampled = capture();
    ExpectPixel(multisampled, 28, 24, kRearTint);
    ExpectPixel(multisampled, 42, 24, kBlocker);
    Expect(
        renderer.ComposeToImage(view, kCell).pixels_ == multisampled.pixels_,
        "Glass with programmable samples did not publish its resolved image");

    // Both variants keep glass in linear light until the final camera raster. The normal
    // SceneView paint remains available for composition after rendering a private scene.
    constexpr auto kForwardAces = OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC, 1.2f);
    scene.mirrored_msaa_ = false;
    renderer.SetOutputTransform(kForwardAces);
    for (const bool rearCapture : {true, false}) {
        scene.transmission_backfaces_enabled_ = rearCapture;
        Detail::Compositor planner;
        const auto&        plan =
            planner.Build(view, kCell, 1, {1, 1, 1, 1}, kForwardAces, true, {}, false, false, true);
        const auto* cameraDraw = std::get_if<Detail::DrawPass>(&plan.passes_.back());
        Expect(
            plan.passes_.size() == 2 && cameraDraw && cameraDraw->transmission_source_ &&
                plan.targets_[*cameraDraw->transmission_source_].hdr_ &&
                plan.targets_[*cameraDraw->transmission_source_].UsesMirroredSampleLocations() &&
                plan.targets_[plan.output_target_].srgb_resolved_ &&
                !plan.targets_[plan.output_target_].hdr_,
            "Forward ACES mixed the display color with the linear transmission backdrop");
        planner.Finish(false);
        const auto retained = capture();
        const auto direct   = renderer.RenderToImage(scene, camera, kCell);
        ExpectPixel(direct, 28, 24, ReadPixel(retained, 28, 24));
        ExpectPixel(direct, 42, 24, ReadPixel(retained, 42, 24));
        Expect(
            renderer.ComposeToImage(view, kCell).pixels_ == retained.pixels_,
            "Standalone forward ACES changed the retained scene layer");
    }
    scene.transmission_backfaces_enabled_ = true;
    scene.mirrored_msaa_ = true;
    renderer.SetOutputTransform({.linear_hdr_ = true});
    scene.SetMsaaSamples(1);
    scene.SetSsaa({.samples_ = 4});
    const auto jittered = capture();
    ExpectPixel(jittered, 28, 24, kRearTint);
    ExpectPixel(jittered, 42, 24, kBlocker);

    // The rear capture is consumed immediately, so two Views and all their jittered draws
    // can borrow the same auxiliary attachment at a matching extent and sample count. A second
    // background makes stale mips visible if a reused capture publishes the first View's color.
    // Give the first child the standalone clear explicitly because child Views are isolated.
    scene.background_ = Color{1, 1, 1, 1};
    Scene alternate;
    alternate.SetSsaa({.samples_ = 4});
    alternate.mirrored_msaa_ = true;
    alternate.background_ = Color{0.25f, 0.5f, 0.75f, 1.0f};
    // Fractional LOD forces the second View to sample the regenerated lower levels.
    MeshStandardMaterial frosted = glass;
    frosted.ior_                 = 1.2f;
    frosted.roughness_           = 0.65f;
    alternate.Add(std::make_shared<Mesh>(shell->GetGeometry(), frosted));
    const SceneView alternateView{alternate, camera};
    ViewGroup group;
    group.Add(SceneView{scene, camera}).SetBounds({0, 0, kCell.width_, kCell.height_});
    group.Add(SceneView{alternate, camera}).SetBounds(
        {kCell.width_, 0, kCell.width_, kCell.height_});
    constexpr PixelSize kPair{2 * kCell.width_, kCell.height_};
    Detail::Compositor compositor;
    const auto& plan = compositor.Build(group, kPair, 1, {});
    Expect(plan.transmission_scratch_.size() == 1 &&
               plan.targets_[plan.transmission_scratch_.front()].transmission_backdrop_ &&
               std::ranges::count_if(plan.passes_, [&](const auto& operation) {
                   const auto* draw = std::get_if<Detail::DrawPass>(&operation);
                   return draw && draw->transmission_source_ == plan.transmission_scratch_.front();
               }) == 8,
           "Sequential Views and SSAA samples did not reuse the rear capture attachment");
    const auto alternateImage = renderer.RenderToImage(alternateView, kCell);
    const auto pair           = renderer.RenderToImage(group, kPair);
    const auto alternateTint  = ReadPixel(alternateImage, 28, 24);
    Expect(alternateTint != kRearTint, "Alternate glass backdrop must change the sampled tint");
    Expect(ReadPixel(pair, 28, 24) == ReadPixel(jittered, 28, 24),
           "Grouped capture changed the first View's glass pixel");
    Expect(ReadPixel(pair, kCell.width_ + 28, 24) == alternateTint,
           "Grouped capture did not publish the second View's glass mip chain");
    scene.background_.reset();

    if (renderer.SupportsScreenSpaceAmbientOcclusion()) {
        // Luminous surfaces are unaffected by AO, but still exercise the guide and resume paths.
        scene.SetSsaa({.samples_ = 1});
        MeshStandardMaterial emissive;
        emissive.emissive_ = {0.5f, 0.75f, 1, 1};
        blocker->material_ = emissive;
        scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
        const auto withGuides = capture();
        ExpectPixel(withGuides, 28, 24, kRearTint);
        ExpectPixel(withGuides, 42, 24, kBlocker);
        if (renderer.SupportsScreenSpaceIndirectLight()) {
            /*
             * The beauty pass already owns a separate glass backdrop when its
             * GI gather runs. Both rear tint and foreground depth must survive.
             */
            scene.SetScreenSpaceIndirectLight(
                ScreenSpaceIndirectLightOptions{.mesh_emitters_ = false});
            const auto withBounce = capture();
            ExpectPixel(withBounce, 28, 24, kRearTint);
            ExpectPixel(withBounce, 42, 24, kBlocker);
        }
    }
    renderer.SetOutputTransform({});
    std::cout << "Double-sided glass capture, opaque depth, MSAA and SSAA passed\n";
    return sheet;
}

/**
 * @brief Compare camera-facing sprites with asymmetric textures and inherited transforms.
 * @param renderer Native renderer for the camera, opacity and depth tests.
 * @return Three camera captures in top-down order.
 */
XOS::Nerion::Image TestSprites(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr TextureSampling kNearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_ = TextureSampling::Filter::NEAREST};
    const auto map = std::make_shared<const Texture>(
        Image{{2, 2}, {236, 74, 56, 255, 43, 216, 164, 132,
                       61, 94, 232, 211, 236, 205, 75, 45}},
        TextureColorSpace::LINEAR, kNearest);
    // Request a mip chain through the independent alpha binding even when magnified here.
    auto alphaSampling = kNearest;
    alphaSampling.mipmap_ = TextureSampling::Mipmap::NEAREST;
    const auto opacity = std::make_shared<const Texture>(
        Image{{2, 1}, {255, 54, 0, 255, 0, 195, 255, 255}},
        TextureColorSpace::LINEAR, alphaSampling);

    Scene scene;
    scene.fog_ = Fog{{0.12f, 0.17f, 0.25f, 1}, 4, 10};
    SpriteMaterial textured;
    textured.map_ = map;
    textured.alpha_map_ = Texture::WithCoordinates(opacity, {.offset_ = {0.13f, 0}});
    textured.alpha_test_ = 0.22f;
    textured.opacity_   = 0.84f;
    textured.rotation_  = 0.27f;
    const auto badge = std::make_shared<Sprite>(textured);
    badge->position_.Set(-0.07f, 0.03f, -0.16f);
    badge->scale_.Set(0.82f, 0.92f, 1);
    badge->rotation_.y_ = 0.6f;
    badge->center_ = {0.17f, 0.68f};
    const auto group = std::make_shared<Group>();
    group->position_.Set(-0.92f, 0.45f, 0.7f);
    group->scale_.Set(1.4f, 0.8f, 0.9f);
    group->rotation_.y_ = 0.45f;
    group->Add(badge);
    scene.Add(group);

    // Overlapping depth-independent sprites blend back-to-front around the opaque blocker.
    const auto addSprite = [&](Color color, Vec3 position) {
        SpriteMaterial material;
        material.color_ = color;
        material.opacity_ = 0.5f;
        material.rotation_ = -0.16f;
        material.size_attenuation_ = false;
        material.depth_write_ = false;
        material.fog_ = false;
        const auto sprite = std::make_shared<Sprite>(material);
        sprite->position_ = position;
        sprite->scale_.Set(0.23f, 0.18f, 1);
        scene.Add(sprite);
    };
    addSprite({0.21f, 0.8f, 0.96f, 1}, {0.72f, -0.39f, -0.9f});
    addSprite({0.87f, 0.45f, 0.13f, 1}, {0.55f, -0.36f, 1.3f});
    const auto blocker = std::make_shared<Mesh>(
        Geometry::Plane(0.61f, 0.37f), MeshBasicMaterial{{0.18f, 0.26f, 0.31f, 1}});
    blocker->position_.Set(0.35f, -0.42f, 0.8f);
    scene.Add(blocker);

    // The anchor lies outside the front camera, but its shifted rectangle stays visible.
    const auto edge = std::make_shared<Sprite>();
    edge->material_.color_ = {0.35f, 0.83f, 0.28f, 1};
    edge->position_.Set(2.03f, 0.61f, -0.3f);
    edge->scale_.Set(0.55f, 0.4f, 1);
    edge->center_ = {1, 0.5f};
    scene.Add(edge);

    OrthographicCamera front{-2, 2, 1.5f, -1.5f, 0.5f, 20};
    PerspectiveCamera perspective{48, 0.5f, 20};
    OrthographicCamera tilted{-2, 2, 1.5f, -1.5f, 0.5f, 20};
    const std::array<Camera*, 3> cameras{&front, &perspective, &tilted};
    front.position_.Set(0, 0, 6);
    perspective.position_.Set(0, 0, 6);
    tilted.position_.Set(4, 2, 5);
    for (auto* camera : cameras) {
        camera->LookAt(0, 0, 0);
    }

    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({12 / 255.0f, 20 / 255.0f, 28 / 255.0f, 1});
    Image sheet{{kSize.width_, 3 * kSize.height_},
                std::vector<std::uint8_t>(12 * kSize.width_ * kSize.height_)};
    for (std::size_t row = 0; row < cameras.size(); ++row) {
        const auto image = renderer.RenderToImage(SceneView{scene, *cameras[row]}, kSize);
        if (row == 0) {
            Expect(ReadPixel(image, 122, 28)[1] > 100, "The clipped sprite lost its visible edge");
        }
        std::copy(image.pixels_.begin(), image.pixels_.end(),
                  sheet.pixels_.data() + row * image.pixels_.size());
    }

    Scene probes;
    const auto probe = std::make_shared<Sprite>();
    probe->scale_.Set(0.4f, 0.3f, 1);
    probe->material_.color_ = {1, 0, 0, 1};
    probes.Add(probe);
    const auto area = [&](float z) {
        probe->position_.z_ = z;
        const auto image = renderer.RenderToImage(SceneView{probes, perspective}, kSize);
        std::size_t covered{};
        for (std::size_t offset = 0; offset < image.pixels_.size(); offset += 4) {
            covered += image.pixels_[offset] > 128;
        }
        return covered;
    };
    const auto near = area(2);
    const auto far  = area(-2);
    Expect(far > 4 && near > 2 * far, "Perspective attenuation did not shrink the far sprite");
    probe->material_.size_attenuation_ = false;
    const auto fixedNear = area(2);
    const auto fixedFar  = area(-2);
    Expect(fixedNear == fixedFar, "Fixed projected sprite size changed with depth");
    const auto bounds = SceneBounds::From(probes);
    Expect(bounds && bounds->minimum_.z_ == -2 && bounds->maximum_.z_ == -2,
           "The camera-independent bounds of a fixed-size sprite must follow its anchor");

    // Submit the trailing mesh after the sprite while its texels sit behind it.
    const auto plane = Geometry::Plane(1, 1);
    std::vector<Vertex> vertices(plane->Vertices().begin(), plane->Vertices().end());
    for (auto& vertex : vertices) {
        vertex.position_.z_ = -0.7f;
    }
    auto trailing = std::make_shared<Mesh>(
        std::make_shared<const Geometry>(
            vertices, std::vector<std::uint32_t>(plane->Indices().begin(), plane->Indices().end())),
        MeshBasicMaterial{{0, 1, 0, 1}, {}, 0.5f, true});
    trailing->position_.z_ = 0.3f;
    trailing->render_order_ = 1;
    probes.Add(trailing);
    probe->position_.z_ = 0;
    probe->material_.opacity_ = 0.5f;
    renderer.SetTransparentBackground(true);
    const SceneView view{probes, front};
    const auto capture = [&] { return renderer.RenderToImage(view, kSize); };
    ExpectPixel(capture(), 64, 48, {128, 0, 0, 128});
    probe->material_.depth_write_ = false;
    ExpectPixel(capture(), 64, 48, {64, 128, 0, 192});
    probe->layers_.Set(1);
    ExpectPixel(capture(), 64, 48, {0, 128, 0, 128});

    /*
     * A sprite can sample either map on its own. The green mask must leave tint RGB intact,
     * and removing it must restore the base texture's alpha without reusing its UV state.
     */
    Scene singleMaps;
    SpriteMaterial pin;
    pin.color_ = {1, 0, 0, 1};
    pin.alpha_map_ = std::make_shared<const Texture>(Image{1, 1, {255, 64, 255, 255}});
    const auto pinNode = singleMaps.CreateChild<Sprite>(pin);
    const SceneView mapView{singleMaps, front};
    ExpectPixel(renderer.RenderToImage(mapView, kSize), 64, 48, {64, 0, 0, 64});
    pinNode->material_.alpha_test_ = 0.5f;
    ExpectPixel(renderer.RenderToImage(mapView, kSize), 64, 48, {0, 0, 0, 0});
    pinNode->material_.alpha_map_.reset();
    pinNode->material_.alpha_test_ = 0.0f;
    pinNode->material_.map_ = std::make_shared<const Texture>(Image{1, 1, {128, 255, 0, 128}});
    ExpectPixel(renderer.RenderToImage(mapView, kSize), 64, 48, {64, 0, 0, 128});
    renderer.SetTransparentBackground(false);
    return sheet;
}

/**
 * @brief Capture all depth layouts under both camera models and verify raw channel payloads.
 * @param renderer Device used for the offscreen pass and checkpoint readback.
 * @return Contact sheet with RGB and replicated alpha, ordered by camera and depth layout.
 */
XOS::Nerion::Image TestMeshDepthMaterial(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kCell{48, 32};
    constexpr std::array kPackings{
        DepthPacking::BASIC, DepthPacking::RG, DepthPacking::RGB, DepthPacking::RGBA};
    constexpr float kFrontDepth = (52.0f + (93.0f + 171.25f / 256.0f) / 256.0f) / 256.0f;
    constexpr float kFrontZ     = 3.0f - 8.0f * kFrontDepth;
    constexpr std::array<Pixel, 4> kFrontBytes{{
        {203, 203, 203, 255}, {52, 93, 0, 255}, {52, 93, 171, 255}, {52, 93, 171, 64}}};
    constexpr std::array<Pixel, 4> kRearBytes{{
        {183, 183, 183, 255}, {72, 0, 0, 255}, {72, 0, 0, 255}, {72, 0, 0, 0}}};

    const auto quad = Geometry::Plane(0.9f, 1.12f);
    const SkinVertex influence{{0, 0, 0, 0}, {1, 0, 0, 0}};
    MorphTarget morph;
    morph.positions_.assign(quad->Vertices().size(), {0, 0, 0.25f});
    const auto deformed = std::make_shared<const Geometry>(
        std::vector<Vertex>(quad->Vertices().begin(), quad->Vertices().end()),
        std::vector<std::uint32_t>(quad->Indices().begin(), quad->Indices().end()),
        std::vector<SkinVertex>(quad->Vertices().size(), influence),
        std::vector<MorphTarget>{std::move(morph)});
    auto joint = std::make_shared<Group>();
    joint->position_.Set(-0.75f, 0, kFrontZ - 0.125f);
    auto skin = std::make_shared<Skin>();
    skin->joints_.emplace_back(joint);
    skin->inverse_bind_.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    const auto front = std::make_shared<Mesh>(deformed, MeshDepthMaterial{});
    front->skin_ = std::move(skin);
    front->SetMorphWeight(0, 0.5f);

    MeshDepthMaterial cutout;
    cutout.alpha_test_ = 0.5f;
    cutout.map_ = std::make_shared<const Texture>(Image{{2, 1}, {
        255, 255, 255, 0, 255, 255, 255, 255}});
    cutout.alpha_map_ = std::make_shared<const Texture>(Image{{2, 1}, {
        255, 0, 255, 255, 255, 255, 255, 255}});
    cutout.displacement_map_ = std::make_shared<const Texture>(
        Image{{1, 1}, {255, 0, 0, 255}});
    cutout.displacement_scale_ = 0.25f;
    cutout.displacement_bias_  = -0.125f;
    const auto rear = std::make_shared<Mesh>(quad, cutout);
    rear->position_.Set(0.75f, 0, 0.625f);

    Scene scene;
    scene.Add(joint);
    scene.Add(front);
    scene.Add(rear);
    OrthographicCamera orthographic{-1.5f, 1.5f, 1, -1, 1, 9};
    PerspectiveCamera perspective{60, 1, 9};
    for (auto* camera : std::array<Camera*, 2>{&orthographic, &perspective}) {
        camera->position_.Set(0, 0, 4);
        camera->LookAt(0, 0, 0);
    }
    SceneView orthographicView{scene, orthographic};
    SceneView perspectiveView{scene, perspective};
    const PostCapture depthBytes;
    orthographicView.SetPostEffects({PostEffect::Save(depthBytes)});
    perspectiveView.SetPostEffects({PostEffect::Save(depthBytes)});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);

    // Read the uncomposited checkpoint. RGBA depth's alpha byte can be zero at a covered pixel.
    const auto read = [&](const SceneView& view) {
        static_cast<void>(renderer.RenderToImage(view, kCell));
        return renderer.CaptureToImage(depthBytes);
    };
    constexpr PixelSize kSheet{4 * kCell.width_, 4 * kCell.height_};
    // Byte offset of the lower half that visualizes the stored alpha channels.
    constexpr auto kAlphaOffset = (kSheet.height_ / 2) * kSheet.width_ * 4;
    Image sheet{kSheet, std::vector<std::uint8_t>(4 * kSheet.width_ * kSheet.height_)};
    for (int row = 0; row < 2; ++row) {
        const auto& view = row == 0 ? orthographicView : perspectiveView;
        for (int column = 0; column < 4; ++column) {
            front->material_.Depth()->depth_packing_ = kPackings[column];
            rear->material_.Depth()->depth_packing_  = kPackings[column];
            const auto image = read(view);
            if (row == 0) {
                ExpectPixel(image, 12, 16, kFrontBytes[column], 1);
                ExpectPixel(image, 40, 16, kRearBytes[column], 1);
                ExpectPixel(image, 32, 16, {0, 0, 0, 0}, 0);
            }
            for (int y = 0; y < kCell.height_; ++y) {
                const auto source = static_cast<std::size_t>(y * kCell.width_) * 4;
                const auto target = static_cast<std::size_t>(
                    (row * kCell.height_ + y) * sheet.size_.width_ + column * kCell.width_) * 4;
                std::copy_n(image.pixels_.data() + source, kCell.width_ * 4,
                            sheet.pixels_.data() + target);
                // The PPM stores RGB. The lower half records alpha in a grayscale cell.
                auto* alpha = sheet.pixels_.data() + target + kAlphaOffset;
                for (int x = 0; x < kCell.width_; ++x) {
                    const auto byte = image.pixels_[source + 4 * x + 3];
                    std::fill_n(alpha + 4 * x, 3, byte);
                    alpha[4 * x + 3] = 255;
                }
            }
        }
    }

    // Exercise the two map bindings independently so a shared cutoff cannot hide a wrong slot.
    rear->material_.map_.reset();
    ExpectPixel(read(orthographicView), 32, 16, {0, 0, 0, 0}, 0);
    rear->material_.map_ = cutout.map_;
    rear->material_.Depth()->alpha_map_.reset();
    ExpectPixel(read(orthographicView), 32, 16, {0, 0, 0, 0}, 0);
    rear->material_.Depth()->displacement_map_.reset();
    ExpectPixel(read(orthographicView), 40, 16, {76, 0, 0, 0}, 1);

    // Verify the grayscale preview blends opacity and the same deformed vertices can draw edges.
    front->material_.Depth()->depth_packing_ = DepthPacking::BASIC;
    front->material_.opacity_ = 0.5f;
    ExpectPixel(read(orthographicView), 12, 16, {102, 102, 102, 128}, 1);
    front->material_.wireframe_ = true;
    ExpectPixel(read(orthographicView), 11, 18, {0, 0, 0, 0}, 0);

    /*
     * A perspective capture detects a height edit even with a constant normal color. Moving
     * the model supplies a control for the equivalent offset from a one-texel height map.
     */
    Scene normals;
    MeshNormalMaterial raised;
    raised.displacement_map_   = cutout.displacement_map_;
    raised.displacement_scale_ = 1.125f;
    raised.displacement_bias_  = -0.125f;
    const auto normalMesh = normals.CreateChild<Mesh>(quad, raised);
    const SceneView normalView{normals, perspective};
    constexpr PixelSize kProbe{128, 96};
    const auto raisedNormals = renderer.RenderToImage(normalView, kProbe);
    normalMesh->material_.Normal()->displacement_map_.reset();
    const auto flatNormals = renderer.RenderToImage(normalView, kProbe);
    normalMesh->position_.z_ = 1;
    Expect(raisedNormals.pixels_ != flatNormals.pixels_ &&
               raisedNormals.pixels_ == renderer.RenderToImage(normalView, kProbe).pixels_,
           "Normal-only shading did not apply the same vertex displacement as geometry");

    /*
     * Place the camera's near plane behind the masked caster. Only the directional atlas
     * can reveal the height change, independently of the camera depth material shader.
     */
    Scene shadows;
    shadows.shadows_enabled_ = true;
    shadows.shadow_map_size_ = 128;
    const auto ground = shadows.CreateChild<Mesh>(Geometry::Plane(5, 5), ShadowMaterial{});
    ground->receive_shadow_ = true;
    const auto caster = shadows.CreateChild<Mesh>(quad, cutout);
    caster->cast_shadow_ = true;
    caster->material_.shadow_side_ = MaterialSide::DOUBLE;
    caster->position_.z_ = 1;
    const auto light = shadows.CreateChild<DirectionalLight>();
    light->position_.Set(3, 0, 5);
    light->cast_shadow_ = true;
    light->shadow_extent_ = 3;
    OrthographicCamera belowCaster{-2.5f, 2.5f, 2.5f, -2.5f, 3.5f, 12};
    belowCaster.position_.z_ = 4;
    const SceneView shadowView{shadows, belowCaster};
    const auto raisedShadow = renderer.RenderToImage(shadowView, kProbe);
    caster->material_.Depth()->displacement_map_.reset();
    const auto flatShadow = renderer.RenderToImage(shadowView, kProbe);
    caster->position_.z_ += 0.125f;
    Expect(raisedShadow.pixels_ != flatShadow.pixels_ &&
               raisedShadow.pixels_ == renderer.RenderToImage(shadowView, kProbe).pixels_,
           "A displaced masked caster did not match its equivalent light-space geometry");
    renderer.SetTransparentBackground(false);
    return sheet;
}

/**
 * @brief Verify tinted shadow-only coverage from two independent lights.
 * @param renderer Device used for the readbacks and reference capture.
 * @return The initial shadow receiver on transparent black.
 */
XOS::Nerion::Image TestShadowMaterial(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;

    ShadowMaterial material;
    material.color_   = {0.75f, 0.375f, 0.125f, 1};
    material.opacity_ = 0.8f;
    auto receiver = std::make_shared<Mesh>(Geometry::Plane(4, 3), material);
    receiver->receive_shadow_ = true;
    scene.Add(receiver);

    auto caster = std::make_shared<Mesh>(Geometry::Box(1.6f, 1.1f, 0.2f));
    caster->position_.z_ = 1.2f;
    caster->cast_shadow_ = true;
    scene.Add(caster);

    // Opposite angles separate the single-shadow regions while preserving an overlap.
    const auto makeLight = [&](float x, float strength, float energy) {
        auto light = std::make_shared<DirectionalLight>(Color{0.1f, 0.9f, 0.5f, 1}, energy);
        light->position_.Set(x, 0, 6);
        light->cast_shadow_          = true;
        light->shadow_extent_        = 2.5f;
        light->shadow_.far_plane_    = 16;
        light->shadow_.radius_       = 0;
        light->shadow_.intensity_    = strength;
        scene.Add(light);
        return light;
    };
    const auto left  = makeLight(3, 0.5f, 0);
    const auto right = makeLight(-3, 0.75f, 3);

    // Clip the caster out of the color camera while keeping it visible to the light cameras.
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 5.5f, 10};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);
    const auto capture = [&] { return renderer.RenderToImage(view, kSize); };
    const auto image = capture();
    ExpectPixel(image, 8, 48, {0, 0, 0, 0});
    ExpectPixel(image, 32, 48, {77, 38, 13, 102});
    ExpectPixel(image, 64, 48, {134, 67, 22, 179});
    ExpectPixel(image, 96, 48, {115, 57, 19, 153});

    /*
     * Place the receiver's local plane through the center of an overlapping shadow
     * pixel. Its fractional coverage must modulate the tint as well as the sample mask.
     */
    scene.SetMsaaSamples(4);
    scene.local_clipping_enabled_         = true;
    receiver->material_.alpha_to_coverage_ = true;
    const auto unclipped = capture();
    constexpr float kEdge = 2.0f / kSize.width_;
    receiver->material_.clipping_.SetPlanes(std::array{ClippingPlane{{1, 0, 0}, -kEdge}});
    const auto        clipped = capture();
    const std::size_t edge    = (48 * kSize.width_ + 64) * 4;
    Expect(clipped.pixels_[edge + 3] > 0 &&
               clipped.pixels_[edge + 3] < unclipped.pixels_[edge + 3] &&
               clipped.pixels_[edge] < unclipped.pixels_[edge],
           "Alpha-to-coverage did not soften the local edge of a shadow receiver");
    ExpectPixel(clipped, 62, 48, {0, 0, 0, 0});
    scene.SetMsaaSamples(1);
    scene.local_clipping_enabled_          = false;
    receiver->material_.alpha_to_coverage_ = false;

    // Shadow coverage is independent of the direct irradiance of a casting light.
    left->intensity_ = 8;
    Expect(capture().pixels_ == image.pixels_, "Light energy changed shadow material");
    right->cast_shadow_ = false;
    ExpectPixel(capture(), 64, 48, {77, 38, 13, 102});
    // Compare the same heavily biased receiver against an unrestricted pass. Native compare
    // samplers can clamp the reference against their depth format's numeric range.
    left->shadow_.bias_ = 2;
    const auto biased = capture();
    caster->frustum_culled_ = false;
    Expect(capture().pixels_ == biased.pixels_, "Shadow bounds changed a positive depth bias");
    caster->frustum_culled_ = true;
    left->shadow_.bias_ = 0;
    right->cast_shadow_ = true;
    receiver->receive_shadow_ = false;
    ExpectPixel(capture(), 64, 48, {0, 0, 0, 0});
    receiver->receive_shadow_ = true;
    scene.shadows_enabled_ = false;
    ExpectPixel(capture(), 64, 48, {0, 0, 0, 0});
    scene.shadows_enabled_ = true;
    caster->cast_shadow_ = false;
    ExpectPixel(capture(), 64, 48, {0, 0, 0, 0});

    // Submit this translucent mesh after the receiver even though its vertices sit behind it.
    const auto quad = Geometry::Plane(1, 1);
    std::vector<Vertex> vertices(quad->Vertices().begin(), quad->Vertices().end());
    for (auto& vertex : vertices) {
        vertex.position_.z_ = -0.7f;
    }
    const auto trailing = std::make_shared<Mesh>(
        std::make_shared<const Geometry>(
            vertices, std::vector<std::uint32_t>(quad->Indices().begin(), quad->Indices().end())),
        MeshBasicMaterial{{0, 1, 0, 1}, {}, 0.5f, true});
    trailing->position_.z_ = 0.3f;
    trailing->render_order_ = 1;
    scene.Add(trailing);
    ExpectPixel(capture(), 64, 48, {0, 0, 0, 0});
    receiver->material_.Shadow()->depth_write_ = false;
    ExpectPixel(capture(), 64, 48, {0, 128, 0, 128});
    renderer.SetTransparentBackground(false);
    return image;
}

/**
 * @brief Render indexed, instanced and deformed wireframes alongside a solid mesh.
 * @param renderer Native device used to verify topology, buffer reuse and deformation.
 * @return Captured output for the Three.js wireframe fixture.
 */
XOS::Nerion::Image TestMeshWireframe(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    constexpr PixelSize kSize{160, 120};
    const OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 12};
    const std::vector<Vertex> vertices{
        {{-0.51f, -0.37f, 0}, {0, 1}, {0, 0, 1}},
        { {0.52f, -0.37f, 0}, {1, 1}, {0, 0, 1}},
        { {0.52f,  0.38f, 0}, {1, 0}, {0, 0, 1}},
        {{-0.51f,  0.38f, 0}, {0, 0}, {0, 0, 1}}};
    const std::vector<std::uint32_t> indices{0, 1, 2, 0, 2, 3};
    const auto shared = std::make_shared<const Geometry>(vertices, indices);

    MeshBasicMaterial translucent{{0.82f, 0.33f, 0.19f, 1}};
    translucent.wireframe_   = true;
    translucent.transparent_ = true;
    translucent.opacity_     = 0.6f;
    const auto wire = std::make_shared<Mesh>(shared, translucent);
    wire->position_.Set(-0.88f, 0.66f, 0);
    scene.Add(wire);
    const auto solid =
        std::make_shared<Mesh>(shared, MeshBasicMaterial{{0.13f, 0.29f, 0.54f, 1}});
    solid->position_.Set(0.84f, -0.57f, 0);
    scene.Add(solid);

    MeshLambertMaterial lambert;
    lambert.color_     = {0.21f, 0.75f, 0.53f, 1};
    lambert.wireframe_ = true;
    lambert.flat_shaded_ = true;
    auto instances   = std::make_shared<InstancedMesh>(shared, lambert, 2);
    // The placements must share a native line draw even with different colors.
    for (std::size_t index = 0; index < instances->Count(); ++index) {
        auto matrix = instances->GetMatrixAt(index);
        matrix[0] = matrix[5] = 0.6f;
        matrix[12] = index == 0 ? 0.45f : 1.19f;
        matrix[13] = 0.7f;
        instances->SetMatrixAt(index, matrix);
    }
    instances->SetColorAt(1, {0.75f, 0.6f, 1});
    scene.Add(instances);
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, std::numbers::pi_v<float>);
    sun->position_.Set(0, 0, 4);
    scene.Add(sun);

    // The sequential source keeps its original vertex IDs for both Morph and skin lookup.
    const SkinVertex influence{{0, 0, 0, 0}, {1, 0, 0, 0}};
    MorphTarget target;
    target.positions_ = {{}, {}, {0.36f, 0.14f, 0}};
    const auto deformed = std::make_shared<const Geometry>(
        std::vector<Vertex>{
            {{-0.46f, -0.27f, 0}, {0, 1}, {0, 0, 1}},
            { {0.38f, -0.29f, 0}, {1, 1}, {0, 0, 1}},
            {{-0.11f,  0.34f, 0}, {0, 0}, {0, 0, 1}}},
        std::vector<std::uint32_t>{},
        std::vector<SkinVertex>(3, influence),
        std::vector<MorphTarget>{std::move(target)});
    MeshBasicMaterial posed{{0.64f, 0.35f, 0.87f, 1}};
    posed.wireframe_ = true;
    const auto skinned = std::make_shared<Mesh>(deformed, posed);
    const auto joint   = std::make_shared<Group>();
    joint->position_.Set(-0.83f, -0.61f, 0);
    auto skin = std::make_shared<Skin>();
    skin->joints_.emplace_back(joint);
    skin->inverse_bind_.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    skinned->skin_ = std::move(skin);
    skinned->SetMorphWeight(0, 0.5f);
    scene.Add(joint);
    scene.Add(skinned);

    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({12 / 255.0f, 20 / 255.0f, 28 / 255.0f, 1});
    const SceneView view{scene, camera};
    const auto capture = [&] { return renderer.RenderToImage(view, kSize); };
    auto image = capture();
    const auto stats = renderer.LastMeshInstanceStats();
    Expect(
        stats.placements_ == 2 && stats.draw_calls_ == 1,
        "Wireframe instances did not use a single native draw");
    /*
     * An edge has no face derivatives. Flat shading must retain the same lit
     * Lambert colors as the vertex normals even for an instanced line draw.
     */
    lambert.flat_shaded_ = false;
    instances->SetMaterial(lambert);
    Expect(capture().pixels_ == image.pixels_, "Flat shading darkened the lit wireframe edges");
    wire->material_.wireframe_ = false;
    Expect(capture().pixels_ != image.pixels_, "Changing wireframe did not change raster topology");
    wire->material_.wireframe_ = true;
    Expect(capture().pixels_ == image.pixels_, "Reusing wireframe indices changed the output");
    skinned->SetMorphWeight(0, 0);
    Expect(capture().pixels_ != image.pixels_, "Wireframe lost its morph weights");
    skinned->SetMorphWeight(0, 0.5f);
    joint->position_.x_ += 0.28f;
    Expect(capture().pixels_ != image.pixels_, "Wireframe did not follow the skinned joint");

    /*
     * Use only the second triangle and put one vertex outside the viewport.
     * The triangle's original edges must clip as independent lines, leaving
     * no extra edge along the side of the viewport.
     */
    const std::vector<Vertex> clippedVertices{
        {{0.82f, 0.62f, 0}}, {{0.25f, -0.71f, 0}}, {{0.71f, 0.79f, 0}}, {{2.5f, 0.19f, 0}}};
    const auto selected = std::make_shared<const Geometry>(
        clippedVertices, std::vector<std::uint32_t>{0, 1, 2, 1, 3, 2});
    selected->SetDrawRange(3, 3);
    const auto edges = std::make_shared<const Geometry>(
        PrimitiveTopology::LINE_SEGMENTS,
        std::vector<Vertex>{clippedVertices},
        std::vector<std::uint32_t>{1, 3, 3, 2, 2, 1});
    Scene           clippedScene;
    const auto      clippedMesh = clippedScene.CreateChild<Mesh>(selected, posed);
    const SceneView clippedView{clippedScene, camera};
    const auto      clippedImage = renderer.RenderToImage(clippedView, kSize);
    clippedMesh->visible_ = false;
    clippedScene.CreateChild<Line>(edges, posed);
    Expect(
        renderer.RenderToImage(clippedView, kSize).pixels_ == clippedImage.pixels_,
        "Wireframe clipping or an indexed draw range changed its original edges");
    return image;
}

/**
 * @brief Compare instanced Line2 strokes with the corresponding Three.js scenes.
 * @param renderer Native renderer under regression.
 * @return Stacked captures for flat width, DPR, dashes, world width and near-plane clipping.
 */
XOS::Nerion::Image TestWideLines(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr Pixel kBack{12, 20, 28, 255};
    renderer.SetClearColor({12 / 255.0f, 20 / 255.0f, 28 / 255.0f, 1});
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    OrthographicCamera ortho{-2, 2, 1.5f, -1.5f, 0.1f, 1000};
    PerspectiveCamera perspective{60};
    ortho.position_.z_ = perspective.position_.z_ = 4;
    const auto line = [](std::initializer_list<PointVertex> points,
                         const LineMaterial& material,
                         PrimitiveTopology topology = PrimitiveTopology::LINE_STRIP) {
        return std::make_shared<Line2>(
            Line2::CreateGeometry(std::span{points.begin(), points.size()}, topology), material);
    };
    Image sheet{{128, 576}, {}};
    const auto append = [&](const Image& frame) {
        sheet.pixels_.insert(sheet.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
    };

    // Colored endpoint interpolation, a round cap, and an opaque mesh that hides part of the line.
    Scene flat;
    LineMaterial flatStyle;
    flatStyle.width_ = 9.5f;
    flatStyle.vertex_colors_ = true;
    const auto colored = line({
        {{-1.5f, 0.75f, 0}, {1, 0.25f, 0, 1}},
        {{-0.25f, 0.75f, 0}, {0.125f, 1, 0.875f, 1}},
        {{0.75f, 0.25f, 0}, {0.375f, 0.25f, 1, 1}},
        {{1.5f, 0.625f, 0}, {1, 0.75f, 0.125f, 1}}}, flatStyle);
    Expect(colored->GetGeometry()->WideLineSegments().size() == 3,
           "A connected path must contain one instance per adjacent pair");
    flat.Add(colored);
    auto blocker = std::make_shared<Mesh>(
        Geometry::Box(0.33f, 0.42f, 0.125f), MeshBasicMaterial{Color{0, 0, 1, 1}});
    blocker->position_.Set(0, 0.625f, 1);
    flat.Add(blocker);
    const SceneView flatView{flat, ortho};
    const auto solid = renderer.RenderToImage(flatView, kSize);
    ExpectPixel(solid, 12, 24, {255, 64, 0, 255});
    ExpectPixel(solid, 10, 24, kBack);
    ExpectPixel(solid, 12, 19, kBack);
    ExpectPixel(solid, 64, 28, {0, 0, 255, 255});
    append(solid);
    const auto scaled = renderer.RenderToImage(flatView, kSize, 2);
    Expect(ReadPixel(scaled, 10, 24) != kBack, "Logical line width did not scale with DPR");
    append(scaled);

    // This connected path accumulates phase across a right-angle join.
    Scene dashed;
    LineMaterial dashStyle;
    dashStyle.color_ = {0.125f, 1, 0.5f, 1};
    dashStyle.width_ = 7.5f;
    dashStyle.dashed_ = true;
    dashStyle.dash_scale_ = 1.25f;
    dashStyle.dash_offset_ = -0.1f;
    dashStyle.dash_size_ = 0.375f;
    dashStyle.gap_size_ = 0.25f;
    const auto path = line(
        {{{-1.5f, 0.625f, 0}}, {{-0.5f, 0.625f, 0}}, {{-0.5f, -0.5f, 0}}, {{0.9f, -0.5f, 0}}},
        dashStyle);
    const auto segments = path->GetGeometry()->WideLineSegments();
    Expect(segments[1].start_distance_ == 1 && segments[2].start_distance_ == 2.125f,
           "Wide line dashes restart at a join");
    dashed.Add(path);
    dashStyle.color_ = {1, 0.45f, 0.125f, 1};
    dashStyle.opacity_ = 0.5f;
    dashStyle.depth_write_ = false;
    dashed.Add(line({{{-1.5f, -1, 0}}, {{-0.75f, -1, 0}}, {{0.25f, -1, 0}},
                     {{1.25f, -1, 0}}}, dashStyle, PrimitiveTopology::LINE_SEGMENTS));
    LineMaterial loopStyle;
    loopStyle.width_ = 3.5f;
    loopStyle.color_ = {1, 0.75f, 0.25f, 1};
    const auto loop = line({{{0.75f, 0.625f, 0}}, {{1.5f, 0.625f, 0}}, {{1.5f, 0.125f, 0}},
                            {{0.75f, 0.125f, 0}}}, loopStyle, PrimitiveTopology::LINE_LOOP);
    Expect(loop->GetGeometry()->WideLineSegments().back().end_.x_ == 0.75f &&
           loop->GetGeometry()->WideLineSegments().back().end_.y_ == 0.625f,
           "A wide line loop did not return to its starting vertex");
    dashed.Add(loop);
    const auto dash = renderer.RenderToImage(SceneView{dashed, ortho}, kSize);
    ExpectPixel(dash, 19, 28, {32, 255, 128, 255});
    ExpectPixel(dash, 33, 28, kBack);
    ExpectPixel(dash, 40, 28, {32, 255, 128, 255});
    ExpectPixel(dash, 13, 28, kBack);
    ExpectPixel(dash, 19, 80, {134, 67, 30, 255});
    append(dash);

    // The same world-width geometry narrows with perspective distance and stays uniform in ortho.
    Scene world;
    LineMaterial worldStyle;
    worldStyle.width_ = 0.35f;
    worldStyle.world_units_ = true;
    worldStyle.vertex_colors_ = true;
    world.Add(line({
        {{-1.25f, 0.75f, 0}, {0.9f, 0.3f, 0.2f, 1}},
        {{1.25f, 0.75f, 0}, {0.9f, 0.3f, 0.2f, 1}},
        {{-1.25f, -0.9f, -3}, {0.25f, 0.6f, 0.95f, 1}},
        {{1.25f, -0.9f, -3}, {0.25f, 0.6f, 0.95f, 1}}}, worldStyle,
        PrimitiveTopology::LINE_SEGMENTS));
    worldStyle.vertex_colors_ = false;
    worldStyle.color_ = {0.55f, 0.8f, 0.33f, 1};
    worldStyle.width_ = 0.175f;
    worldStyle.dashed_ = true;
    worldStyle.dash_size_ = 0.4f;
    worldStyle.gap_size_ = 0.175f;
    worldStyle.dash_offset_ = 0.0375f;
    world.Add(line({{{-1.25f, 0, -0.5f}}, {{1.25f, 0, -0.5f}}}, worldStyle));
    const auto worldPerspective = renderer.RenderToImage(SceneView{world, perspective}, kSize);
    Expect(ReadPixel(worldPerspective, 64, 33) != kBack &&
           ReadPixel(worldPerspective, 64, 59) != kBack,
           "World-unit strokes lost a perspective segment");
    append(worldPerspective);
    const auto worldOrtho = renderer.RenderToImage(SceneView{world, ortho}, kSize);
    ExpectPixel(worldOrtho, 64, 24, {230, 77, 51, 255});
    ExpectPixel(worldOrtho, 64, 77, {64, 153, 242, 255});
    append(worldOrtho);

    // A line ending behind the camera should retain its visible part at a constant pixel width.
    Scene near;
    LineMaterial clipStyle;
    clipStyle.width_ = 7.5f;
    clipStyle.color_ = {1, 0.625f, 0.125f, 1};
    near.Add(line({{{-2, 0, 0}}, {{0.6f, 0, 4.4f}}}, clipStyle));
    const auto clipped = renderer.RenderToImage(SceneView{near, perspective}, kSize);
    ExpectPixel(clipped, 100, 47, {255, 159, 32, 255});
    ExpectPixel(clipped, 100, 42, kBack);
    append(clipped);
    std::cout << "Wide line caps, dashes, world and pixel width, DPI and clipping passed\n";
    return sheet;
}

/**
 * @brief Compare ordered range culling with submitting the full offscreen geometry.
 * @param renderer Native backend used for the per-pixel comparison.
 */
void TestWideLineCulling(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr auto kPage = Geometry::kWideLineBoundsPageSize;
    const LineSegment hidden{{-500, 30, 0}, {-400, 60, 0}};
    // Put visible strokes after skipped pages, and overlap the surviving pages at equal depth.
    // The edge stroke's centerline is outside the viewport while its antialiased quad is visible.
    std::vector<LineSegment> segments(4 * kPage + 1, hidden);
    segments[kPage] = {{12, 35.5f, 0}, {106, 35.5f, 0}, {1, 0, 0, 0.6f}, {1, 0, 0, 0.6f}};
    segments[3 * kPage] = {{49, 35.5f, 0}, {81, 35.5f, 0}, {0, 1, 0, 0.6f}, {0, 1, 0, 0.6f}};
    segments[2 * kPage] = {{-0.5f, 30, 0}, {-0.5f, 76, 0}};
    segments.back() = {{63, 48, 84}, {67, 49, 0}};
    LineMaterial style;
    style.width_         = 4.5f;
    style.antialias_     = true;
    style.vertex_colors_ = true;
    style.depth_write_   = false;
    const auto line = std::make_shared<Line2>(
        std::make_shared<const Geometry>(std::move(segments)), style);
    Scene scene;
    scene.SetMsaaSamples(1);
    scene.Add(line);
    const auto compare = [&](const Camera& camera, float dpr) {
        const SceneView view{scene, camera};
        line->frustum_culled_ = false;
        const auto full = renderer.RenderToImage(view, kSize, dpr);
        line->frustum_culled_ = true;
        const auto visible = renderer.RenderToImage(view, kSize, dpr);
        Expect(full.pixels_ == visible.pixels_, "Wide line culling changed ordered pixel coverage");
        return visible;
    };

    OrthographicCamera camera{0, 128, 96, 0, 0.1f, 100};
    camera.position_.z_ = 4;
    const auto centered = compare(camera, 1);
    Expect(ReadPixel(centered, 0, 40)[0] > 80, "The padded viewport must keep edge strokes");
    Expect(ReadPixel(centered, 57, 60)[1] > ReadPixel(centered, 57, 60)[0],
           "Surviving transparent ranges must keep their authored order");
    camera.position_.x_ = -512;
    Expect(compare(camera, 1).pixels_ != centered.pixels_, "The camera must change visible ranges");

    // Removing pages ahead of a dash must preserve the cumulative phase stored with the vertices.
    camera.position_.x_ = 0;
    line->material_.dashed_ = true;
    line->material_.dash_size_ = 12;
    line->material_.gap_size_ = 3;
    Expect(compare(camera, 1).pixels_ != centered.pixels_, "The dashed path must change coverage");
    line->material_.dashed_ = false;

    // A supersampled perspective pass can trim an endpoint behind the camera before expanding it.
    scene.SetSsaa({.samples_ = 4});
    PerspectiveCamera perspective{58, 0.1f, 150};
    perspective.position_.Set(64, 48, 83);
    static_cast<void>(compare(perspective, 2));

    // World-space expansion can reach the image from beyond an endpoint clip plane.
    line->material_.world_units_ = true;
    scene.SetSsaa({.samples_ = 1});
    const auto world = compare(camera, 1);
    Expect(ReadPixel(world, 0, 40)[0] > 80, "World-width culling lost a visible edge stroke");
    Detail::Compositor planner;
    const SceneView worldView{scene, camera};
    const auto& plan = planner.Build(worldView, kSize, 1, {});
    Expect(plan.draws_.size() == 1 && !plan.draws_.front().VisibleInstanceRanges().empty() &&
               plan.draws_.front().VisibleInstanceRanges().front().first_ >= kPage,
           "World-width culling submitted a fully hidden first page");
    planner.Finish(false);

    // Reuse the perspective fixture's near-plane crossing with world widths, dash phase,
    // and a supersampled target so the shader reconstructs the same projected eye-space box.
    line->material_.dashed_ = true;
    scene.SetSsaa({.samples_ = 4});
    static_cast<void>(compare(perspective, 2));
}

/**
 * @brief Compute a flat-ended stroke pixel by clipping the rectangle against the pixel square.
 * @param start First endpoint relative to the center of the pixel being evaluated.
 * @param end Last endpoint relative to the center of the pixel being evaluated.
 * @param offset Normal vector scaled by half the stroke width.
 * @return Fraction of the pixel covered by the resulting convex polygon.
 */
double FlatDashPixelArea(const glm::dvec2& start, const glm::dvec2& end, const glm::dvec2& offset) {
    std::vector<glm::dvec2> polygon{start - offset, start + offset, end + offset, end - offset};
    // Each clipping plane retains the inside edges and contributes at most one new vertex per edge.
    for (const auto normal : {
             glm::dvec2{ 1,  0},
             glm::dvec2{-1,  0},
             glm::dvec2{ 0,  1},
             glm::dvec2{ 0, -1}
    }) {
        if (polygon.empty()) {
            return 0;
        }
        std::vector<glm::dvec2> clipped;
        auto                    previous = polygon.back();
        double                  distance = 0.5 - glm::dot(previous, normal);
        for (const auto& point : polygon) {
            const double nextDistance = 0.5 - glm::dot(point, normal);
            if ((distance < 0) != (nextDistance < 0)) {
                clipped.push_back(
                    previous + (point - previous) * (distance / (distance - nextDistance)));
            }
            if (nextDistance >= 0) {
                clipped.push_back(point);
            }
            previous = point;
            distance = nextDistance;
        }
        polygon = std::move(clipped);
    }
    double twiceArea = 0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto& a = polygon[i];
        const auto& b = polygon[(i + 1) % polygon.size()];
        twiceArea += a.x * b.y - b.x * a.y;
    }
    return 0.5 * std::abs(twiceArea);
}

/**
 * @brief Validate flat antialiased edges against independent polygon clipping.
 * @param renderer Native backend used for the single-sample alpha capture.
 */
void TestWideLineDashArea(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{64, 48};
    constexpr int        kTile = 16;
    constexpr double     kDash = 1.375;
    constexpr double     kGap  = 1.75;
    constexpr std::array kWidths{0.25, 1.75, 4.5, 9.0};
    // Exercise near-horizontal edges, axis swaps, all reflections and tiny endpoint rectangles.
    const std::array<glm::dvec2, 12> deltas{
        {{6.25, 0},
         {6.25, 0.0001},
         {6.375, 2.125},
         {3.875, 5.5},
         {0, -6.5},
         {-0.125, 6.25},
         {-4.875, -3.5},
         {6.125, -4.125},
         {0.25, 0.125},
         {3.75, -3.75},
         {-5.125, 3.5},
         {0.0001, -4.25}}
    };
    const auto center = [](std::size_t index) {
        return glm::dvec2{double((index % 4) * kTile) + 8.125, double((index / 4) * kTile) + 7.625};
    };
    const auto phase = [](std::size_t index) { return (index & 1) ? -0.3125 : 0.1875; };

    Scene scene;
    scene.SetMsaaSamples(1);
    for (std::size_t i = 0; i < deltas.size(); ++i) {
        const auto   a        = center(i) - deltas[i] * 0.5;
        const auto   b        = center(i) + deltas[i] * 0.5;
        const auto   geometry = std::make_shared<const Geometry>(std::vector<LineSegment>{
            {{float(a.x), float(a.y), 0}, {float(b.x), float(b.y), 0}}
        });
        LineMaterial material;
        material.antialias_   = true;
        material.dashed_      = true;
        material.width_       = static_cast<float>(kWidths[i % kWidths.size()]);
        material.dash_size_   = kDash;
        material.gap_size_    = i % 3 == 0 ? 0 : kGap;
        material.dash_offset_ = static_cast<float>(phase(i));
        scene.Add(std::make_shared<Line2>(geometry, material));
    }
    OrthographicCamera camera{0, kSize.width_, kSize.height_, 0, 0.1f, 20};
    camera.position_.z_ = 4;
    renderer.SetTransparentBackground(true);
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, kSize);
    renderer.SetTransparentBackground(false);

    // Compute each dash's exact geometric intersection in double precision and compare alpha.
    for (std::size_t i = 0; i < deltas.size(); ++i) {
        const double length    = glm::length(deltas[i]);
        const auto   direction = deltas[i] / length;
        const auto   normal =
            glm::dvec2{direction.y, -direction.x} * (0.5 * kWidths[i % kWidths.size()]);
        const auto start = center(i) - deltas[i] * 0.5;
        const int  tileX = int(i % 4) * kTile;
        const int  tileY = int(i / 4) * kTile;
        for (int y = tileY; y < tileY + kTile; ++y) {
            for (int x = tileX; x < tileX + kTile; ++x) {
                const auto origin = start - glm::dvec2{x + 0.5, y + 0.5};
                double     area   = 0;
                if (i % 3 == 0) {
                    area = FlatDashPixelArea(origin, origin + deltas[i], normal);
                } else {
                    constexpr double kPeriod = kDash + kGap;
                    const auto       offset  = phase(i);
                    for (double dash = std::floor(offset / kPeriod) * kPeriod - offset;
                         dash < length;
                         dash += kPeriod) {
                        const double first = std::max(0.0, dash);
                        const double last  = std::min(length, dash + kDash);
                        if (first < last) {
                            area += FlatDashPixelArea(
                                origin + direction * first, origin + direction * last, normal);
                        }
                    }
                }
                const auto expected = std::lround(area * 255);
                const auto actual   = ReadPixel(image, x, kSize.height_ - y - 1)[3];
                Expect(
                    std::abs(actual - expected) <= 2, "Flat dash alpha differs from clipped area");
            }
        }
    }
}

/**
 * @brief Verify wide-line coverage, occlusion and compositing at one and four samples.
 * @param renderer Native renderer under regression.
 * @return Linear RGB reference scene for comparison with the supersampled Three.js fixture.
 */
XOS::Nerion::Image TestWideLineAntialias(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{128, 96};
    constexpr Pixel     kBack{12, 20, 28, 255};
    const Color         background{12 / 255.0f, 20 / 255.0f, 28 / 255.0f, 1};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor(background);

    // One scene unit maps to one physical pixel, with +Y up and the pixel origin at the top left.
    OrthographicCamera camera{0, 128, 96, 0, 0.1f, 20};
    camera.position_.z_ = 4;
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto addStroke = [&](Vec3 start, Vec3 end, const LineMaterial& style) {
        const std::array points{PointVertex{start}, PointVertex{end}};
        auto stroke = std::make_shared<Line2>(Line2::CreateGeometry(points), style);
        scene.Add(stroke);
        return stroke;
    };
    LineMaterial style;
    style.width_     = 7.5f;
    style.color_     = {1, 0.25f, 0.125f, 1};
    style.antialias_ = true;
    const auto diagonal = addStroke({13.25f, 75.75f, 0}, {111.5f, 61.25f, 0}, style);

    // A quarter-pixel stroke centered between two rows must contribute equally to both rows.
    style.width_ = 0.25f;
    style.color_ = {0.25f, 1, 0.5f, 0.4f};
    const auto hairline = addStroke({15.25f, 48, 0}, {112.5f, 48, 0}, style);

    style.width_       = 4.5f;
    style.color_       = {1, 0.75f, 0.25f, 1};
    style.opacity_     = 0.65f;
    style.dashed_      = true;
    style.dash_size_   = 9.75f;
    style.gap_size_    = 4.5f;
    style.dash_offset_ = -1.25f;
    const auto dashed = addStroke({17.125f, 40.5f, 0}, {113.25f, 30.75f, 0}, style);

    style.width_       = 4.25f;
    style.color_       = {0.25f, 0.6f, 1, 1};
    style.opacity_     = 1;
    style.dashed_      = false;
    style.world_units_ = true;
    const auto world = addStroke({20.375f, 20.25f, 0}, {106, 9.625f, 0}, style);

    // Add opaque surfaces after the lines to check that edge blending sees the full backdrop.
    const auto addBlocker = [&](float width, float height, const Color& color, Vec3 position) {
        auto mesh = std::make_shared<Mesh>(Geometry::Box(width, height, 0.25f), MeshBasicMaterial{color});
        mesh->position_ = position;
        scene.Add(mesh);
    };
    addBlocker(16, 16, {0.125f, 0.25f, 0.75f, 1}, {53, 70, -1});
    addBlocker(10, 14, {0, 0, 1, 1}, {87, 65, 1});

    const SceneView view{scene, camera};
    const auto smoothed = renderer.RenderToImage(view, kSize);
    ExpectPixel(smoothed, 40, 24, {255, 64, 32, 255});
    ExpectPixel(smoothed, 53, 26, {255, 64, 32, 255});
    ExpectPixel(smoothed, 87, 31, {0, 0, 255, 255});
    ExpectPixel(smoothed, 64, 47, {18, 49, 41, 255});
    ExpectPixel(smoothed, 64, 48, {18, 49, 41, 255});
    ExpectPixel(smoothed, 64, 49, kBack);
    ExpectPixel(smoothed, 64, 81, {64, 153, 255, 255});

    // A transparent View must preserve fractional coverage and multiply it by authored opacity.
    renderer.SetTransparentBackground(true);
    const auto transparent = renderer.RenderToImage(view, kSize);
    Expect(std::abs(ReadPixel(transparent, 64, 47)[3] - 32) <= 1,
           "Analytic coverage did not survive the transparent View");
    hairline->material_.opacity_ = 0.5f;
    const auto faded = renderer.RenderToImage(view, kSize);
    Expect(std::abs(ReadPixel(faded, 64, 47)[3] - 6) <= 1,
           "Analytic coverage did not multiply vertex tint alpha and opacity");
    hairline->material_.opacity_ = 1;
    renderer.SetTransparentBackground(false);

    // Prove the fractional rows come from the material on the same single-sample target.
    for (const auto& stroke : {diagonal, hairline, dashed, world}) {
        stroke->material_.antialias_ = false;
    }
    const auto hard = renderer.RenderToImage(view, kSize);
    ExpectPixel(hard, 64, 47, kBack);
    ExpectPixel(hard, 64, 48, kBack);

    // Splitting a visible stroke into depth-varying segments must preserve coverage and opacity.
    Scene joinScene;
    joinScene.SetMsaaSamples(1);
    style.world_units_ = false;
    style.color_       = {0.25f, 1, 0.5f, 1};
    style.width_       = 4.5f;
    style.dash_size_   = 24;
    style.gap_size_    = 12;
    style.dash_offset_ = 0;
    style.opacity_     = 0.55f;
    const PointVertex first{{17.25f, 12.25f, -0.4625f}};
    const PointVertex join{{63.5f, 12.25f, 0}};
    const PointVertex last{{111.75f, 12.25f, 0.4825f}};
    const std::array singlePath{first, last};
    const std::array splitPath{first, join, last};
    const auto unsplitGeometry = Line2::CreateGeometry(singlePath);
    const auto joinedGeometry  = Line2::CreateGeometry(splitPath);
    auto single = std::make_shared<Line2>(unsplitGeometry, style);
    auto split  = std::make_shared<Line2>(joinedGeometry, style);
    joinScene.Add(single);
    joinScene.Add(split);
    const SceneView joinView{joinScene, camera};
    // Exercise each coverage branch with the same authored screen projection.
    for (const auto [worldUnits, dashed] :
         {std::pair{false, false}, std::pair{false, true}, std::pair{true, false}, std::pair{true, true}}) {
        single->material_.world_units_ = worldUnits;
        split->material_.world_units_  = worldUnits;
        single->material_.dashed_ = dashed;
        split->material_.dashed_  = dashed;
        single->visible_ = true;
        split->visible_  = false;
        const auto unsplit = renderer.RenderToImage(joinView, kSize);
        single->visible_ = false;
        split->visible_  = true;
        const auto joined = renderer.RenderToImage(joinView, kSize);
        Expect(ReadPixel(unsplit, 63, 83)[1] > 120, "The connection must lie on the visible stroke");
        for (std::uint32_t y = 80; y <= 87; ++y) {
            for (std::uint32_t x = 61; x <= 66; ++x) {
                const auto expected = ReadPixel(unsplit, x, y);
                const auto actual   = ReadPixel(joined, x, y);
                for (std::size_t channel = 0; channel < 4; ++channel) {
                    Expect(std::abs(actual[channel] - expected[channel]) <= 1,
                           "A continuous stroke changed coverage at an internal join");
                }
            }
        }
    }
    // Independent capsules must keep their coverage when either projected axis reverses.
    Scene axisScene;
    axisScene.SetMsaaSamples(1);
    std::vector<LineSegment> axes{
        {{14.25f, 15.5f, 0}, {22.25f, 69.75f, 0}},
        {{51.5f, 67.25f, 0}, {65.25f, 16.5f, 0}},
        {{78.5f, 56.25f, 0}, {121.75f, 58.5f, 0}},
        {{82.25f, 22.5f, 0}, {120.5f, 22.5f, 0}}};
    auto reverseAxes = axes;
    for (auto& segment : reverseAxes) {
        std::swap(segment.start_, segment.end_);
    }
    LineMaterial axisStyle;
    axisStyle.antialias_ = true;
    const auto forward = std::make_shared<Line2>(
        std::make_shared<const Geometry>(std::move(axes)), axisStyle);
    const auto reverse = std::make_shared<Line2>(
        std::make_shared<const Geometry>(std::move(reverseAxes)), axisStyle);
    axisScene.Add(forward);
    axisScene.Add(reverse);
    const SceneView axisView{axisScene, camera};
    for (const float width : {0.25f, 2.5f}) {
        forward->material_.width_ = reverse->material_.width_ = width;
        forward->visible_ = true;
        reverse->visible_ = false;
        const auto expected = renderer.RenderToImage(axisView, kSize);
        forward->visible_ = false;
        reverse->visible_ = true;
        const auto actual = renderer.RenderToImage(axisView, kSize);
        Expect(ReadPixel(expected, 96, 73) != kBack, "The subpixel axis test must draw a visible stroke");
        for (std::size_t byte = 0; byte < expected.pixels_.size(); ++byte) {
            Expect(std::abs(int(expected.pixels_[byte]) - int(actual.pixels_[byte])) <= 1,
                   "Reversing a constant-depth capsule changed its coverage");
        }
    }

    // Identity vertex colors select the full strip with the same authored tint. Exercise both
    // dash directions and the phase integral used when a pattern repeats within one pixel.
    forward->visible_ = true;
    reverse->visible_ = false;
    forward->material_.dashed_ = true;
    forward->material_.dash_size_ = 4.5f;
    forward->material_.gap_size_ = 3.25f;
    forward->material_.dash_offset_ = -1.5f;
    for (const float scale : {1.125f, -1.125f, 24.0f}) {
        forward->material_.dash_scale_ = scale;
        forward->material_.vertex_colors_ = true;
        const auto fullStrip = renderer.RenderToImage(axisView, kSize);
        forward->material_.vertex_colors_ = false;
        const auto quad = renderer.RenderToImage(axisView, kSize);
        for (std::size_t byte = 0; byte < fullStrip.pixels_.size(); ++byte) {
            Expect(std::abs(int(fullStrip.pixels_[byte]) - int(quad.pixels_[byte])) <= 1,
                   "Using one quad changed the analytic dashed coverage");
        }
    }

    /*
     * Four-sample opaque strokes must write full tint to each surviving sample.
     * Resolving over blue catches a second attenuation of red before coverage.
     */
    Scene coverageScene;
    coverageScene.SetMsaaSamples(4);
    LineMaterial coverageStyle;
    coverageStyle.color_             = {1, 0, 0, 1};
    coverageStyle.width_             = 5;
    coverageStyle.alpha_to_coverage_ = true;
    const std::array coveragePath{
        PointVertex{{12.25f, 60.25f, 0}}, PointVertex{{116.5f, 36.25f, 0}}};
    auto coverageStroke = std::make_shared<Line2>(Line2::CreateGeometry(coveragePath), coverageStyle);
    coverageScene.Add(coverageStroke);
    renderer.SetClearColor({0, 0, 1, 1});
    const SceneView coverageView{coverageScene, camera};
    const auto      coverageImage = renderer.RenderToImage(coverageView, kSize);
    ExpectPixel(coverageImage, 64, 47, {255, 0, 0, 255});
    ExpectPixel(coverageImage, 64, 40, {0, 0, 255, 255});
    unsigned mixedSamples = 0;
    for (std::size_t byte = 0; byte < coverageImage.pixels_.size(); byte += 4) {
        const int red  = coverageImage.pixels_[byte];
        const int blue = coverageImage.pixels_[byte + 2];
        Expect(std::abs(red + blue - 255) <= 2, "Wide-line coverage darkened the resolved edge");
        mixedSamples += red > 1 && blue > 1;
    }
    Expect(mixedSamples > 30, "Wide-line alpha-to-coverage lost fractional edges");

    /*
     * Interior samples all see the stroke geometry. Here only alpha-to-coverage
     * can reveal the blue backdrop, since the material stays in the opaque queue.
     */
    coverageStroke->material_.color_.a_ = 0.5f;
    const auto halfCoverage = ReadPixel(renderer.RenderToImage(coverageView, kSize), 64, 47);
    Expect(halfCoverage[0] > 32 && halfCoverage[2] > 32 &&
               std::abs(halfCoverage[0] + halfCoverage[2] - 255) <= 2,
           "Wide-line alpha did not become a hardware coverage mask");
    coverageStroke->material_.alpha_to_coverage_ = false;
    ExpectPixel(renderer.RenderToImage(coverageView, kSize), 64, 47, {255, 0, 0, 255});

    TestWideLineCulling(renderer);
    TestWideLineDashArea(renderer);
    std::cout << "Wide line coverage, MSAA, joins, culling, occlusion and alpha passed\n";
    return smoothed;
}

/**
 * @brief Capture a Gaussian asset with the fixed camera used by the WebGL comparison.
 * @param renderer Backend under test.
 * @param path Trained PLY or packed Gaussian asset.
 * @param hdr Preserve floating-point precision during transparency blending.
 * @return Display-sRGB pixels over a neutral background.
 */
XOS::Nerion::Image CaptureGaussianReference(
    XOS::Nerion::Isolated& renderer, const std::filesystem::path& path, bool hdr) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.Add(GaussianSplatLoader{}.Load(path));
    PerspectiveCamera camera{32, 0.2f, 200};
    camera.position_.Set(0.84f, -1.70f, 0.82f);
    camera.LookAt(-0.12f, 0, 0);
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = hdr});
    return renderer.RenderToImage(SceneView{scene, camera}, {960, 640});
}

/**
 * @brief Measure unique camera poses without reusing either of the cached Gaussian projections.
 * @param renderer GPU backend used for the synchronous offscreen frame timings.
 * @param options GPU configuration used when measuring completion without a pixel transfer.
 * @param path Gaussian asset to rotate through the same camera path on each build.
 * @param completionOnly Wait for GPU completion without downloading the rendered pixels.
 */
void BenchmarkGaussianOrbit(
    XOS::Nerion::Isolated&              renderer,
    const XOS::Nerion::IsolatedOptions& options,
    const std::filesystem::path&        path,
    bool                                completionOnly) {
    using namespace XOS::Nerion;
    using Clock = std::chrono::steady_clock;

    constexpr PixelSize       kSize{1920, 1280};
    constexpr unsigned        kWarmup = 6;
    constexpr unsigned        kFrames = 36;
    constexpr Color           kClear{0.035f, 0.055f, 0.08f, 1};
    constexpr OutputTransform kOutput{.srgb_ = true};
    const auto                cloud = GaussianSplatLoader{}.Load(path);
    const glm::vec3           target{-0.12f, 0, 0};
    const auto        projection = glm::perspectiveRH_ZO(glm::radians(32.0f), 1.5f, 0.2f, 200.0f);
    PerspectiveCamera camera{32, 0.2f, 200};
    camera.LookAt(target.x, target.y, target.z);
    Scene scene;
    scene.Add(cloud);
    SceneView view{scene, camera};
    renderer.SetClearColor(kClear);
    renderer.SetOutputTransform(kOutput);
    const auto         device = completionOnly ? Detail::MakeDevice(options) : nullptr;
    Detail::Compositor compositor;

    // Use the same physical pixel size and camera path for the CPU and offscreen measurements.
    for (const float scale : {0.0f, 1.0f, 0.5f}) {
        const bool submit = scale > 0;
        if (submit) {
            view.SetResolutionScale(scale);
        }
        std::vector<double> elapsed;
        std::size_t         instances       = 0;
        double              cpuMilliseconds = 0;
        for (unsigned i = 0; i < kWarmup + kFrames; ++i) {
            const float     azimuth = 0.30f + 0.032f * float(i);
            const glm::vec3 position =
                target + glm::vec3{1.85f * std::sin(azimuth), -1.0f, 1.85f * std::cos(azimuth)};
            const auto start    = Clock::now();
            const auto cpuStart = std::clock();
            if (submit) {
                camera.position_.Set(position.x, position.y, position.z);
                if (device) {
                    // Submit the same View plan and wait for the GPU without copying its pixels.
                    const auto& frame = compositor.Build(view, kSize, 1, kClear, kOutput);
                    device->RenderOffscreenAndWait(frame);
                    compositor.Finish(true);
                } else {
                    static_cast<void>(renderer.RenderToImage(view, kSize));
                }
            } else {
                const auto eye = glm::lookAtRH(position, target, glm::vec3{0, 1, 0});
                const auto geometry =
                    GaussianProjectionCache::Project(*cloud, projection * eye, eye, kSize);
                instances += geometry ? geometry->GaussianInstances().size() : 0;
            }
            if (i >= kWarmup) {
                elapsed.push_back(
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count());
                cpuMilliseconds += 1000.0 * double(std::clock() - cpuStart) / CLOCKS_PER_SEC;
            }
        }
        std::ranges::sort(elapsed);
        const char* label      = !submit ? "CPU projection and sort"
                                         : (scale == 1 ? "Full-size View" : "Half-resolution View");
        const char* completion = !submit ? "" : device ? " to GPU completion" : " plus readback";
        std::cout << label << completion << ", p50 " << elapsed[kFrames / 2] << " ms, p95 "
                  << elapsed[(kFrames - 1) * 95 / 100] << " ms, mean CPU "
                  << cpuMilliseconds / kFrames << " ms";
        if (!submit) {
            std::cout << ", average visible splats " << instances / (kWarmup + kFrames);
        }
        std::cout << '\n';
    }
}

/**
 * @brief Check that comparison sort and parallel scatter order floats and exact ties identically.
 */
void TestGaussianDepthOrder() {
    using XOS::Nerion::Detail::GaussianDepthOrder;
    constexpr std::uint32_t                      kCount = 65793;
    GaussianDepthOrder                           sorter;
    std::vector<std::uint64_t>                   keys;
    std::vector<std::pair<float, std::uint32_t>> comparison;
    keys.reserve(kCount);
    comparison.reserve(kCount);
    // Repeated depths cross work blocks. The odd size also exercises a partial final block.
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const auto  value = (i * 2654435761u) % 1024;
        const float depth =
            i % 4 == 0 ? (i % 8 == 0 ? -0.0f : 0.0f)
                       : std::ldexp(static_cast<float>(int(value) - 512), int(i % 129) - 64);
        keys.push_back(GaussianDepthOrder::Key(depth, i));
        comparison.emplace_back(depth, i);
    }
    std::ranges::sort(comparison);
    const auto order = sorter.Sort(keys);
    Expect(order.size() == comparison.size(), "Gaussian depth sort dropped keys");
    for (std::size_t i = 0; i < order.size(); ++i) {
        Expect(
            static_cast<std::uint32_t>(order[i]) == comparison[i].second,
            "Gaussian depth sort changed depth or source tie order");
    }
}

/**
 * @brief Verify Gaussian file decoding, covariance, sorting, and opaque depth occlusion.
 * @param renderer Backend used to read back the targeted scene.
 * @return Scene image used for comparing native devices.
 */
XOS::Nerion::Image TestGaussianSplats(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    TestGaussianDepthOrder();
    const auto temporary = XOS::Common::TemporaryDirectory::Create();
    Expect(static_cast<bool>(temporary), "Could not create the Gaussian test directory");
    const auto& directory  = temporary.GetValue().Path();
    const auto  packedPath = directory / "model.splat";
    const auto  plyPath    = directory / "model.ply";
    {
        std::ofstream stream{packedPath, std::ios::binary};
        const auto number = [&](float value) {
            const auto bits = std::bit_cast<std::uint32_t>(value);
            for (unsigned i = 0; i < 4; ++i) {
                stream.put(static_cast<char>((bits >> (8 * i)) & 255u));
            }
        };
        // Give the nearer red splat first in the file so missing depth sorting changes the pixel.
        for (const bool front : {true, false}) {
            for (const float value : {0.0f, 0.0f, front ? 0.35f : -0.35f, 0.32f, 0.10f, 0.10f}) {
                number(value);
            }
            const std::array<unsigned char, 8> fields{
                static_cast<unsigned char>(front ? 255 : 0), 0,
                static_cast<unsigned char>(front ? 0 : 255), 128, 246, 128, 128, 177};
            stream.write(reinterpret_cast<const char*>(fields.data()), fields.size());
        }
        Expect(bool(stream), "Could not write the packed Gaussian fixture");
    }
    {
        std::ofstream stream{plyPath, std::ios::binary};
        stream << "ply\nformat ascii 1.0\nelement vertex 1\n";
        for (const auto* field : {"y", "z", "x", "f_dc_0", "f_dc_1", "f_dc_2", "opacity",
             "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3", "f_rest_0",
             "f_rest_1", "f_rest_2", "f_rest_3", "f_rest_4", "f_rest_5", "f_rest_6",
             "f_rest_7", "f_rest_8"}) {
            stream << "property float " << field << '\n';
        }
        stream << "end_header\n2 3 1 0 0 0 0 -1 -2 -3 2 0 0 0 0 0 0 0 0 0 0 0 0\n";
    }
    const auto ply = GaussianSplatLoader{}.Load(plyPath, TextureColorSpace::LINEAR);
    const auto& parsed = ply->Splats().front();
    Expect(ply->Splats().size() == 1 && parsed.position_.x_ == 1 &&
               parsed.position_.y_ == 2 && parsed.position_.z_ == 3 &&
               std::abs(parsed.scale_.x_ - std::exp(-1.f)) < 1e-5f &&
               parsed.rotation_[0] == 1 && parsed.color_.a_ == 0.5f,
           "PLY field order or Gaussian parameter decoding is incorrect");
    Expect(ModelLoader{}.Load(plyPath).scene_->Children().size() == 1,
           "ModelLoader did not expose the trained cloud as a scene node");
    const auto cloud = GaussianSplatLoader{}.Load(packedPath, TextureColorSpace::LINEAR);
    Expect(cloud->Splats().size() == 2 && cloud->Splats()[0].position_.z_ > 0 &&
               cloud->Splats()[1].color_.b_ == 1,
           "Packed Gaussian fields were decoded in the wrong order");
    const auto previewCloud = cloud->CreatePreview(1);
    Expect(previewCloud->Splats().size() == 1 && cloud->Splats().size() == 2 &&
               previewCloud->Splats()[0].scale_.x_ > cloud->Splats()[0].scale_.x_,
           "Gaussian preview changed the source or lost its instance budget");
    Scene scene;
    scene.Add(cloud);
    auto blocker = std::make_shared<Mesh>(
        Geometry::Plane(0.14f, 0.5f), MeshBasicMaterial{{0, 1, 0, 1}});
    blocker->position_.Set(-0.17f, 0, 0.8f);
    scene.Add(blocker);
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.z_ = 5;
    SceneView view{scene, camera};
    renderer.SetTransparentBackground(true);
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    auto image = renderer.RenderToImage(view, {128, 128});
    ExpectPixel(image, 64, 64, {126, 0, 63, 189}, 3);
    ExpectPixel(image, 58, 64, {0, 255, 0, 255}, 1);
    ExpectPixel(image, 5, 5, {0, 0, 0, 0}, 0);
    Expect(ReadPixel(image, 74, 54)[3] > 70 && ReadPixel(image, 74, 74)[3] < 10,
           "The Gaussian covariance was not rotated within the camera plane");
    Expect(renderer.RenderToImage(view, {128, 128}).pixels_ == image.pixels_,
           "An unchanged Gaussian view produced an unstable draw");

    // Preview resolution changes the raster, while composition retains the original view size.
    view.SetResolutionScale(0.5f);
    const auto preview = renderer.RenderToImage(view, {128, 128});
    Expect(preview.size_ == image.size_ && preview.pixels_ != image.pixels_,
           "Reduced SceneView raster did not preserve layout while changing sampling");
    ExpectPixel(preview, 58, 64, {0, 255, 0, 255}, 1);
    view.SetResolutionScale(1);
    Expect(renderer.ComposeToImage(view, {128, 128}).pixels_ == preview.pixels_,
           "Compose-only changed the retained preview when the requested scale changed");
    Expect(renderer.RenderToImage(view, {128, 128}).pixels_ == image.pixels_,
           "An updated full-resolution view did not restore the previous image");

    // At a pixel center, a 0.256-pixel sigma loses peak opacity but keeps its integrated coverage.
    Scene subpixel;
    const auto cloudlet = std::make_shared<GaussianSplats>(std::vector<GaussianSplat>{{
        .position_ = {0.015625f, -0.015625f, 0},
        .scale_ = {0.008f, 0.008f, 0.008f},
        .color_ = {1, 1, 1, 0.8f},
    }});
    subpixel.Add(cloudlet);
    const auto filtered = renderer.RenderToImage(SceneView{subpixel, camera}, {128, 128});
    ExpectPixel(filtered, 64, 64, {37, 37, 37, 37}, 1);
    renderer.SetTransparentBackground(false);
    std::cout << "Gaussian PLY and .splat, ellipse rotation, depth, alpha and subpixel filtering passed\n";
    return image;
}

/**
 * @brief Time warmed, instanced FatLine frames and the same readback on each native backend.
 * @param renderer Offscreen renderer used by the benchmark.
 * @param count Number of source line segments.
 * @param spread Whether to distribute consecutive ranges across sixteen View-width bands.
 */
void BenchmarkWideLines(XOS::Nerion::Isolated& renderer, std::size_t count, bool spread) {
    using namespace XOS::Nerion;
    using Clock = std::chrono::steady_clock;
    constexpr auto kSize = sample::kWideLineWorkloadSize;
    const unsigned samples = count >= sample::kWideLineWorkloadCount ? 13 : 25;
    Scene scene;
    const auto lines = sample::AddWideLineWorkload(scene, count, spread);
    const auto style = lines->material_;
    auto camera = sample::WideLineWorkloadCamera();
    const SceneView view{scene, camera};
    const auto started = Clock::now();
    static_cast<void>(renderer.RenderToImage(view, kSize));
    const auto first = std::chrono::duration<double, std::milli>(Clock::now() - started);
    std::cout << "FatLine " << count << " first render and readback " << first.count()
              << " ms (includes native initialization and geometry upload), "
              << lines->GetGeometry()->WideLineSegments().size_bytes() << " geometry bytes\n";

    // Share the same warm-up and readback path across the full and diagnostic workloads.
    const auto measure = [&](std::string_view label) {
        for (unsigned i = 0; i < 5; ++i) {
            static_cast<void>(renderer.RenderToImage(view, kSize));
        }
        std::vector<double> elapsed(samples);
        for (auto& sample : elapsed) {
            const auto start = Clock::now();
            static_cast<void>(renderer.RenderToImage(view, kSize));
            sample = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
        std::ranges::sort(elapsed);
        std::cout << "FatLine " << count << " segments at 768x512 " << label << " render + readback p50 "
                  << elapsed[samples / 2] << " ms, p90 " << elapsed[samples * 9 / 10]
                  << " ms, " << samples << " samples\n";
    };
    if (spread) {
        // Check that dropped ranges do not change blending or coverage before timing them.
        const auto selected = renderer.RenderToImage(view, kSize);
        measure("screen solid spatial");
        lines->frustum_culled_ = false;
        const auto full = renderer.RenderToImage(view, kSize);
        Expect(selected.pixels_ == full.pixels_, "Spatial benchmark culling changed the image");
        measure("screen solid spatial without culling");
        return;
    }
    measure("screen solid");
    lines->material_.dashed_ = true;
    measure("screen dashed");
    lines->material_.world_units_ = true;
    measure("world dashed");

    // Retain the transparency and depth controls while switching off geometric pixel coverage.
    lines->material_              = style;
    lines->material_.antialias_   = false;
    lines->material_.transparent_ = true;
    measure("screen solid without AA");

    // Submit the same geometry and shader with every quad beyond the right clip plane.
    // Keep the readback extent and camera scale to compare with the visible draw.
    lines->material_ = style;
    lines->frustum_culled_ = false;
    camera.position_.x_ = -2 * kSize.width_;
    const auto clipped = renderer.RenderToImage(view, kSize);
    measure("screen solid clipped");
    lines->visible_ = false;
    const auto empty = renderer.RenderToImage(view, kSize);
    Expect(clipped.pixels_ == empty.pixels_, "The clipped line benchmark unexpectedly covered pixels");
    measure("empty target");
}

/**
 * @brief Report FBX content and optionally draw it through the normal native render path.
 * @param renderer Renderer instance used by the test or capture.
 * @param path Local filesystem path for this operation.
 * @param output Destination resource or buffer receiving the result.
 */
void TestFbxAsset(
    XOS::Nerion::Isolated&               renderer,
    const std::filesystem::path& path,
    const std::filesystem::path& output) {
    using namespace XOS::Nerion;
    const auto                   asset = ModelLoader{}.Load(path);
    std::vector<const Object3D*> pending{asset.scene_.get()};
    std::size_t                  meshes{};
    std::size_t                  skinMeshes{};
    std::size_t                  textured{};
    std::size_t                  lambert{};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        if (const auto* mesh = dynamic_cast<const Mesh*>(node)) {
            ++meshes;
            skinMeshes += mesh->skin_ != nullptr;
            textured += mesh->material_.map_ != nullptr;
            lambert += mesh->material_.Lambert() != nullptr;
        }
        for (const auto& child : node->Children()) {
            pending.push_back(child.get());
        }
    }
    Expect(meshes != 0, "The FBX file imported no triangle meshes");
    std::cout << path.filename().string() << ": " << meshes << " meshes, " << skinMeshes
              << " skins, " << textured << " diffuse maps, " << lambert << " Lambert, "
              << asset.animations_.size()
              << " clips\n";
    if (!output.empty()) {
        Scene      scene;
        const auto camera = XOS::Nerion::sample::FitModelCamera(*asset.scene_);
        scene.Add(asset.scene_);
        auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
        light->position_.Set(1, 3, 5);
        scene.Add(std::move(light));
        scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 0.35f));
        WritePpm(renderer.RenderToImage(SceneView{scene, camera}, {480, 360}), output);
    }
}

/**
 * @brief Draw the pinned binary FBX at one channel weight using fixed linear colors and framing.
 * @param renderer Device used for the headless capture.
 * @param path Path to Three.js r187 morph_test.fbx.
 * @param weight Influence to assign to the authored Key 1 channel.
 * @return Top-down RGB reference image with opaque coverage.
 */
XOS::Nerion::Image
CaptureFbxBlendShape(XOS::Nerion::Isolated& renderer, const std::filesystem::path& path, float weight) {
    using namespace XOS::Nerion;

    const auto asset  = ModelLoader{}.Load(path);
    const auto meshes = asset.MorphMeshes();
    Expect(meshes.size() == 1, "Expected one morphable mesh in the pinned FBX fixture");
    Expect(
        meshes.front()->GetGeometry()->MorphTargets().size() == 1,
        "Expected the pinned FBX fixture to contain one target");
    Expect(asset.SetMorphWeight("Key 1", weight) == 1, "The pinned FBX channel was not found");
    meshes.front()->material_ = MeshBasicMaterial{
        {0.87f, 0.56f, 0.21f, 1}
    };

    // Frame every pose with the same camera around the authored undeformed bounds.
    const auto bounds = SceneBounds::From(*asset.scene_);
    Expect(bounds.has_value(), "The pinned FBX fixture has no renderable bounds");
    const Vec3 center{
        (bounds->minimum_.x_ + bounds->maximum_.x_) * 0.5f,
        (bounds->minimum_.y_ + bounds->maximum_.y_) * 0.5f,
        (bounds->minimum_.z_ + bounds->maximum_.z_) * 0.5f};
    PerspectiveCamera camera{37, 1, 1000};
    camera.position_.Set(center.x_ + 40, center.y_ + 100, center.z_ + 500);
    camera.LookAt(center.x_, center.y_, center.z_);
    Scene scene;
    scene.Add(asset.scene_);
    renderer.SetClearColor({0.038f, 0.063f, 0.11f, 1});
    return renderer.RenderToImage(SceneView{scene, camera}, {384, 320});
}

/**
 * @brief Capture a sampled pose from the pinned Mixamo FBX with neutral linear materials.
 * @param renderer Native GPU device used for capture.
 * @param path Path to the published Samba Dancing FBX.
 * @param time Clip time in seconds.
 * @return Linear RGB pose using the same camera as Three.js.
 */
XOS::Nerion::Image
CaptureFbxAnimation(XOS::Nerion::Isolated& renderer, const std::filesystem::path& path, double time) {
    using namespace XOS::Nerion;
    const auto asset = ModelLoader{}.Load(path);
    const auto clip  = std::ranges::find_if(
        asset.animations_, [](const auto& animation) { return animation->name_ == "mixamo.com"; });
    Expect(
        clip != asset.animations_.end() && (*clip)->duration_ > time,
        "Missing the Mixamo animation or source time in the FBX fixture");

    std::vector<Object3D*> nodes{asset.scene_.get()};
    std::size_t            joints = 0;
    while (!nodes.empty()) {
        auto* node = nodes.back();
        nodes.pop_back();
        if (auto* mesh = dynamic_cast<Mesh*>(node)) {
            mesh->material_ = MeshBasicMaterial{
                {0.76f, 0.53f, 0.28f, 1}
            };
            if (mesh->skin_) {
                joints = std::max(joints, mesh->skin_->joints_.size());
            }
        }
        for (const auto& child : node->Children()) {
            nodes.push_back(child.get());
        }
    }
    Expect(joints >= 50, "The Samba FBX did not bind its joint palette");

    AnimationMixer mixer;
    mixer.ClipAction(*clip).Play();
    mixer.SetTime(time);
    Scene scene;
    scene.Add(asset.scene_);
    PerspectiveCamera camera{48, 1, 1000};
    camera.position_.Set(110, 142, 350);
    camera.LookAt(0, 91, 0);
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    return renderer.RenderToImage(SceneView{scene, camera}, {480, 480});
}

/**
 * @brief Check custom output coverage, masked conversion and the identity fallback.
 * @param renderer Device used to execute the custom curve.
 */
void TestCustomToneMappingCoverage(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{16, 8};
    Canvas2D canvas;
    canvas.FillRect({0, 0, 12, 8}, {4, 2, 0.5f, 0.5f});
    const CanvasView view{canvas};
    renderer.SetTransparentBackground(true);
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({ToneMapping::CUSTOM, 1, false});
    const auto linear = renderer.RenderToImage(view, kSize);
    ExpectPixel(linear, 2, 4, {128, 98, 25, 128}, 1);
    ExpectPixel(linear, 14, 4, {0, 0, 0, 0}, 0);

    Scene maskScene;
    auto maskPlate = std::make_shared<Mesh>(Geometry::Plane(6, 8), MeshBasicMaterial{});
    maskPlate->position_.Set(3, 4, 0);
    maskScene.Add(std::move(maskPlate));
    OrthographicCamera camera{0, 16, 8, 0, 0.1f, 20};
    camera.position_.z_ = 4;
    // Output-stage masking must retain the original HDR input outside the selected region.
    renderer.SetPostEffects({PostEffect::Mask(maskScene, camera), PostEffect::OUTPUT});
    renderer.SetOutputTransform({ToneMapping::CUSTOM, 1, true});
    const auto encoded = renderer.ComposeToImage(view, kSize);
    ExpectPixel(encoded, 2, 4, {128, 114, 61, 128}, 1);
    ExpectPixel(encoded, 9, 4, {255, 255, 64, 128}, 1);
    ExpectPixel(encoded, 14, 4, {0, 0, 0, 0}, 0);

    renderer.SetCustomToneMapping({});
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({ToneMapping::CUSTOM, 0, false});
    const auto identity = renderer.ComposeToImage(view, kSize);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    Expect(identity.pixels_ == renderer.ComposeToImage(view, kSize).pixels_,
           "An empty custom curve must use the same output as the HDR identity transform");
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
}

/**
 * @brief Capture stock and custom output curves against log-spaced HDR swatches.
 * @param renderer Device used to recompose the same retained linear-HDR View.
 * @return Image with one row of swatches per exposure and output curve.
 */
XOS::Nerion::Image CaptureToneMapping(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    using namespace XOS::Nerion::Benchmark;

    // Each curve sees the same four hue ramps. All swatches are exactly representable in RGBA16F.
    constexpr std::array kRamps{
        Color{      1,      1,         1, 1},
        Color{      1, 0.125f, 0.015625f, 1},
        Color{0.0625f,      1,     0.25f, 1},
        Color{      0, 0.125f,         1, 1}
    };
    constexpr std::array kCurves{
        ToneMapping::NONE,
        ToneMapping::LINEAR,
        ToneMapping::REINHARD,
        ToneMapping::CINEON,
        ToneMapping::ACES_FILMIC,
        ToneMapping::AGX,
        ToneMapping::NEUTRAL,
        ToneMapping::CUSTOM};
    constexpr int       kColumns = 40;
    constexpr int       kCellW   = 8;
    constexpr int       kCellH   = 6;
    constexpr PixelSize kTile{kColumns * kCellW, static_cast<int>(kRamps.size()) * kCellH};
    constexpr int       kVariants = 2;

    Canvas2D hdr;
    for (std::size_t row = 0; row < kRamps.size(); ++row) {
        for (int column = 0; column < kColumns; ++column) {
            // Four steps per stop expose small curve differences around black and gray.
            const float radiance =
                column == 0 ? 0.0f : std::ldexp(1.0f + 0.25f * (column % 4), column / 4 - 6);
            const auto& ramp = kRamps[row];
            hdr.FillRect(
                {float(column * kCellW), float(row * kCellH), kCellW, kCellH},
                {ramp.r_ * radiance, ramp.g_ * radiance, ramp.b_ * radiance, 1});
        }
    }

    // Build a single HDR backing target, then vary the output curve without redrawing the View.
    const CanvasView view{hdr};
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.UpdateView(view, kTile);
    ShaderOptions custom;
    custom.program_ = std::make_shared<const FullscreenShader>(ShaderSources{
        kToneMappingFixtureFragment,
        kToneMappingFixtureMetalFragment,
        {std::begin(kToneMappingFixtureFragmentSpirv), std::end(kToneMappingFixtureFragmentSpirv)},
        kToneMappingFixtureD3d12Fragment});
    custom.uniforms_[0][0] = 0.75f;
    custom.uniforms_[6][3] = 42.0f;
    renderer.SetCustomToneMapping(custom);
    Image atlas{
        {kTile.width_, kTile.height_ * static_cast<int>(kCurves.size()) * kVariants},
        {}
    };
    atlas.pixels_.reserve(static_cast<std::size_t>(atlas.size_.width_) * atlas.size_.height_ * 4);
    for (const auto curve : kCurves) {
        // Exercise the implicit final conversion as well as an explicit Output entry in the stack.
        renderer.SetPostEffects({});
        renderer.SetOutputTransform({curve, 0.75f, true, true});
        const auto encoded = renderer.ComposeToImage(view, kTile);
        atlas.pixels_.insert(atlas.pixels_.end(), encoded.pixels_.begin(), encoded.pixels_.end());

        renderer.SetPostEffects({PostEffect::OUTPUT});
        renderer.SetOutputTransform({curve, 1.5f, false, true});
        const auto linear = renderer.ComposeToImage(view, kTile);
        atlas.pixels_.insert(atlas.pixels_.end(), linear.pixels_.begin(), linear.pixels_.end());
    }
    TestCustomToneMappingCoverage(renderer);
    std::cout << "Custom tone mapping, exposure, masked output and transparent coverage passed\n";
    return atlas;
}

/**
 * @brief Verify history images ping-pong, with failed and preview plans leaving history intact.
 */
void TestAfterimagePlanning() {
    using namespace XOS::Nerion;
    Detail::Compositor compositor;
    Canvas2D           canvas;
    CanvasView         view{canvas};
    view.SetPostEffects({PostEffect::Afterimage()});

    // Read only the temporal pass. The source raster and final composite are unrelated targets.
    const auto inspect = [&](bool preview) {
        const auto& frame = compositor.Build(view, {8, 8}, 1, {}, {}, true, {}, false, preview);
        for (const auto& pass : frame.passes_) {
            if (const auto* effect = std::get_if<Detail::PostProcessPass>(&pass)) {
                return std::pair{
                    frame.targets_[effect->target_].image_,
                    effect->overlay_ ? frame.targets_[*effect->overlay_].image_ : nullptr};
            }
        }
        throw std::runtime_error("Afterimage plan omitted the temporal pass");
    };
    const auto [first, firstRead] = inspect(false);
    Expect(first && !firstRead, "Afterimage must seed history without sampling an empty texture");
    compositor.Finish(true);

    const auto [snapshot, snapshotRead] = inspect(true);
    Expect(
        !snapshot && snapshotRead == first, "Preview must use scratch and read accepted history");
    compositor.Finish(true);
    const auto [discarded, failedRead] = inspect(false);
    Expect(
        discarded && discarded != first && failedRead == first, "Afterimage must avoid feedback");
    compositor.Finish(false, true);

    const auto [second, secondRead] = inspect(false);
    Expect(
        second && second != first && secondRead == first,
        "Failed temporal work replaced the accepted history");
    compositor.Finish(true);
    const auto [reused, reusedRead] = inspect(false);
    Expect(reused == first && reusedRead == second, "Afterimage allocated a third history texture");
    compositor.Finish(true);

    // Two occurrences in one stack must read separate histories. Reordering or inserting a
    // stage changes which input each occurrence sees and starts fresh.
    view.SetPostEffects({PostEffect::Afterimage(0.9f), PostEffect::Afterimage(0.7f)});
    const auto&                                     layered = compositor.Build(view, {8, 8}, 1, {});
    std::array<std::shared_ptr<const std::byte>, 2> layeredTargets;
    std::size_t                                     stage = 0;
    for (const auto& pass : layered.passes_) {
        if (const auto* effect = std::get_if<Detail::PostProcessPass>(&pass)) {
            Expect(!effect->overlay_, "A changed stack re-used history from its old topology");
            layeredTargets.at(stage++) = layered.targets_[effect->target_].image_;
        }
    }
    Expect(
        stage == 2 && layeredTargets[0] && layeredTargets[1] &&
            layeredTargets[0] != layeredTargets[1],
        "Two stages shared a history texture");
    compositor.Finish(true);
    const auto& continued = compositor.Build(view, {8, 8}, 1, {});
    stage                 = 0;
    for (const auto& pass : continued.passes_) {
        if (const auto* effect = std::get_if<Detail::PostProcessPass>(&pass)) {
            Expect(
                effect->overlay_ &&
                    continued.targets_[*effect->overlay_].image_ == layeredTargets.at(stage++),
                "Stage sampled its neighbor's history");
        }
    }
    compositor.Finish(true);
}

/**
 * @brief Exercise rollback, export and idle scheduling without submitting GPU work.
 */
void TestGlitchPlanning() {
    using namespace XOS::Nerion;
    Detail::Compositor compositor;
    Canvas2D           canvas;
    CanvasView         view{canvas};
    view.SetPostEffects({PostEffect::Glitch()});
    const auto inspect = [&](bool preview) -> std::optional<Detail::GlitchSample> {
        const auto& frame = compositor.Build(view, {8, 8}, 1, {}, {}, true, {}, false, preview);
        for (const auto& operation : frame.passes_) {
            if (const auto* pass = std::get_if<Detail::PostProcessPass>(&operation);
                pass && pass->glitch_) {
                return pass->glitch_;
            }
        }
        Expect(frame.post_process_scratch_.empty(), "Idle Glitch allocated a scratch surface");
        return std::nullopt;
    };
    const auto first = inspect(false);
    Expect(first.has_value(), "Glitch did not generate the first burst");
    compositor.Finish(true);
    const auto preview = inspect(true);
    Expect(
        preview && preview->displacement_ == first->displacement_ &&
            preview->controls_ != first->controls_,
        "Glitch preview lost the original map or played the wrong frame");
    compositor.Finish(true);
    const auto failed = inspect(false);
    Expect(failed && failed->controls_ == preview->controls_, "Export consumed a Glitch frame");
    compositor.Finish(false, true);
    const auto retried = inspect(false);
    Expect(
        retried && retried->controls_ == failed->controls_,
        "Failed submission consumed a Glitch frame");
    compositor.Finish(true);
    for (int frame = 2; frame <= 60; ++frame) {
        const auto sample = inspect(false);
        Expect(
            sample.has_value() == (frame < 27),
            "Glitch bypass did not match the reference interval");
        compositor.Finish(true);
    }
}

/**
 * @brief Exercise independent histories, HDR input, transparent decay and non-mutating export.
 * @param renderer Native graphics device under test.
 */
void TestAfterimage(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{32, 16};
    Canvas2D            leftCanvas;
    Canvas2D            rightCanvas;
    ViewGroup           group;
    auto&               left  = group.Add(CanvasView{leftCanvas});
    auto&               right = group.Add(CanvasView{rightCanvas});
    left.SetBounds({0, 0, 16, 16});
    right.SetBounds({16, 0, 16, 16});
    left.SetPostEffects({PostEffect::Afterimage(0.5f)});
    right.SetPostEffects({PostEffect::Afterimage(0.5f)});
    leftCanvas.FillRect({0, 0, 16, 16}, {0.8f, 0.25f, 0.07f, 1});
    rightCanvas.FillRect({0, 0, 16, 16}, {0, 0.8f, 0.3f, 1});
    renderer.SetTransparentBackground(true);
    const auto first = renderer.RenderToImage(group, kSize);
    ExpectPixel(first, 8, 8, {204, 64, 18, 255});
    ExpectPixel(first, 24, 8, {0, 204, 77, 255});

    leftCanvas       = {};
    rightCanvas      = {};
    const auto faded = renderer.RenderToImage(group, kSize);
    ExpectPixel(faded, 8, 8, {102, 32, 0, 128});
    ExpectPixel(faded, 24, 8, {0, 102, 38, 128});

    const auto png =
        std::filesystem::temp_directory_path() /
        ("nxr-afterimage-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".png");
    renderer.SavePng(left, png);
    std::filesystem::remove(png);
    const auto composed = renderer.ComposeToImage(group, kSize);
    ExpectPixel(composed, 8, 8, {51, 16, 0, 64});
    ExpectPixel(composed, 24, 8, {0, 51, 19, 64});

    // Changing stage layout forgets old trails. Merely adjusting damping retains them.
    left.SetPostEffects({});
    ExpectPixel(renderer.ComposeToImage(group, kSize), 8, 8, {0, 0, 0, 0});
    left.SetPostEffects({PostEffect::Afterimage(0.9f)});
    ExpectPixel(renderer.ComposeToImage(group, kSize), 8, 8, {0, 0, 0, 0});

    // A final frame trail belongs to the supplied root even when another root uses the same
    // renderer.
    Canvas2D         bright;
    Canvas2D         dark;
    const CanvasView firstRoot{bright};
    const CanvasView secondRoot{dark};
    bright.FillRect({0, 0, 32, 16}, {4, 0, 0, 1});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({ToneMapping::REINHARD});
    renderer.SetPostEffects({PostEffect::Afterimage(0.5f), PostEffect::OUTPUT});
    ExpectPixel(renderer.RenderToImage(firstRoot, kSize), 8, 8, {204, 0, 0, 255});
    ExpectPixel(renderer.RenderToImage(secondRoot, kSize), 8, 8, {0, 0, 0, 255});
    bright = {};
    ExpectPixel(renderer.RenderToImage(firstRoot, kSize), 8, 8, {170, 0, 0, 255});
    ExpectPixel(renderer.RenderToImage(firstRoot, {36, 16}), 8, 8, {0, 0, 0, 255});

    bright.FillRect({0, 0, 32, 16}, {4, 0, 0, 1});
    renderer.SetPostEffects({PostEffect::OUTPUT, PostEffect::Afterimage(0.5f)});
    ExpectPixel(renderer.RenderToImage(firstRoot, kSize), 8, 8, {204, 0, 0, 255});
    bright = {};
    renderer.SetPostEffects({PostEffect::OUTPUT, PostEffect::Afterimage(0.75f)});
    ExpectPixel(renderer.RenderToImage(firstRoot, kSize), 8, 8, {153, 0, 0, 255});
    renderer.ResetPostProcessingHistory();
    ExpectPixel(renderer.RenderToImage(firstRoot, kSize), 8, 8, {0, 0, 0, 255});
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    std::cout << "Afterimage history reuse, RGB threshold, alpha, export, and HDR order passed\n";
}

/**
 * @brief Capture cutout, inverted and partial masks in an ordered effect stack.
 * @param renderer Native renderer being compared.
 * @param frameStack Use the final composition stack when true, otherwise a SceneView stack.
 * @return Full fixture image in linear RGBA8.
 */
XOS::Nerion::Image CapturePostMask(XOS::Nerion::Isolated& renderer, bool frameStack) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{96, 64};
    Scene               scene, cutouts, inverse;
    scene.background_ = Color{64.0f / 255, 128.0f / 255, 192.0f / 255, 1};
    MeshBasicMaterial cutout;
    cutout.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    cutout.unlit_.alpha_cutoff_ = 0.5f;
    cutout.map_                 = std::make_shared<const Texture>(Image{
        2, 2, {255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 255, 255}
    });
    auto plane                  = std::make_shared<Mesh>(sample::GlassPlane(2.5f, 2), cutout);
    plane->position_.Set(-1.25f, 0.5f, 0);
    cutouts.Add(plane);
    MeshBasicMaterial invisibleBlend;
    invisibleBlend.opacity_     = 0;
    invisibleBlend.transparent_ = true;
    auto box = std::make_shared<Mesh>(Geometry::Box(1.5f, 1.5f, 0.25f), invisibleBlend);
    box->position_.Set(1.25f, -0.5f, 0);
    inverse.Add(box);
    const OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 20};
    SceneView                view{scene, camera};
    std::vector<PostEffect>  effects{
        PostEffect::Mask(cutouts, camera),
        PostEffect::Colorify(1, 0, 0),
        PostEffect::Mask(inverse, camera, true),
        PostEffect::BrightnessContrast(0.0625f, 0),
        PostEffect::ClearMask(),
        PostEffect::BrightnessContrast(-0.03125f, 0),
        PostEffect::Mask(cutouts, camera, true, false),
        PostEffect::Colorify(0, 1, 0),
        PostEffect::Mask(inverse, camera, false, false),
        PostEffect::BrightnessContrast(0.03125f, 0)};
    renderer.SetOutputTransform({});
    if (frameStack) {
        renderer.SetPostEffects(effects);
    } else {
        view.SetPostEffects(std::move(effects));
    }
    auto image = renderer.RenderToImage(view, size);
    renderer.SetPostEffects({});
    return image;
}

/**
 * @brief Check mask replacement, inversion, discarded fragments and frame/View parity.
 * @param renderer Native backend being verified.
 * @param testPrimitives Whether this capture also exercises point and wide-line coverage.
 * @return Fixture to compare with the Three.js stencil implementation.
 */
XOS::Nerion::Image TestPostMask(XOS::Nerion::Isolated& renderer, bool testPrimitives = true) {
    using namespace XOS::Nerion;
    auto image = CapturePostMask(renderer, false);
    Expect(
        image.pixels_ == CapturePostMask(renderer, true).pixels_,
        "Frame and View post-process masks produced different coverage");
    ExpectPixel(image, 17, 14, {127, 8, 8, 255});
    ExpectPixel(image, 37, 14, {8, 135, 8, 255});
    ExpectPixel(image, 37, 34, {127, 8, 8, 255});
    ExpectPixel(image, 67, 42, {64, 128, 192, 255});
    ExpectPixel(image, 91, 57, {8, 135, 8, 255});

    // An explicit Output remains inside the masked range, including effects in display space.
    constexpr PixelSize size{32, 16};
    const OrthographicCamera camera{-2, 2, 1, -1, 0.1f, 20};
    Scene geometry;
    auto mask = std::make_shared<Mesh>(Geometry::Box(2, 2, 0.25f));
    mask->position_.x_ = -1;
    geometry.Add(mask);
    Canvas2D canvas;
    canvas.FillRect({0, 0, 32, 16}, {0.25f, 0.5f, 0.75f, 0.5f});
    const CanvasView view{canvas};
    renderer.SetTransparentBackground(true);
    const auto unaffected = renderer.RenderToImage(view, size);
    const auto blue = PostEffect::Colorify(0, 0, 1);
    renderer.SetOutputTransform({.srgb_ = true});
    renderer.SetPostEffects({PostEffect::OUTPUT, blue});
    const auto affected = renderer.RenderToImage(view, size);
    renderer.SetPostEffects({PostEffect::Mask(geometry, camera), PostEffect::OUTPUT, blue});
    const auto selective = renderer.RenderToImage(view, size);
    Expect(
        ReadPixel(selective, 6, 7) == ReadPixel(affected, 6, 7) &&
            ReadPixel(selective, 26, 7) == ReadPixel(unaffected, 26, 7) &&
            ReadPixel(selective, 26, 7)[3] == 128,
        "Masked Output changed untouched color or alpha across the color conversion");

    if (testPrimitives) {
        /*
         * Point and stroke snapshots must keep their own footprints when a mask replaces color.
         */
        Scene primitives;
        const auto point = std::make_shared<Points>(
            std::make_shared<const Geometry>(std::vector<PointVertex>{{{-1, 0, 0}}}));
        point->material_.size_       = 6;
        point->material_.opacity_    = 0.5f;
        point->material_.alpha_test_ = 0.25f;
        primitives.Add(point);
        const std::array ends{PointVertex{{0.5f, 0, 0}}, PointVertex{{1.5f, 0, 0}}};
        LineMaterial     stroke;
        stroke.width_       = 4;
        stroke.depth_write_ = false;
        primitives.Add(std::make_shared<Line2>(Line2::CreateGeometry(ends), stroke));
        renderer.SetPostEffects({PostEffect::Mask(primitives, camera), PostEffect::OUTPUT, blue});
        const auto maskedPrimitives = renderer.RenderToImage(view, size);
        Expect(
            ReadPixel(maskedPrimitives, 8, 8) == ReadPixel(affected, 8, 8) &&
                ReadPixel(maskedPrimitives, 8, 6) == ReadPixel(affected, 8, 6) &&
                ReadPixel(maskedPrimitives, 24, 8) == ReadPixel(affected, 24, 8) &&
                ReadPixel(maskedPrimitives, 24, 6) == ReadPixel(affected, 24, 6) &&
                ReadPixel(maskedPrimitives, 16, 8) == ReadPixel(unaffected, 16, 8),
            "Point or wide stroke lost its raster coverage in a post-process mask");
    }

    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    return image;
}

/**
 * @brief Exercise save publication, repeated writes, and reuse after rejected submissions.
 */
void TestSavePlanning() {
    using namespace XOS::Nerion;
    using namespace XOS::Nerion::Detail;
    PostCapture  capture;
    SavedTargets saved;
    Frame        frame;
    const auto   stage = [&](bool preview, PixelSize size = {32, 16}) {
        frame.targets_ = {{.size_ = size}};
        frame.passes_.clear();
        saved.Begin(preview);
        saved.Append(frame, 0, capture, false);
        return *saved.Sample(frame, capture);
    };
    const auto first     = stage(false);
    const auto published = frame.targets_[first].image_;
    Expect(!saved.Published(capture), "Save published a GPU image before submission");
    saved.Finish(frame, true, false);

    const auto next  = stage(false);
    const auto spare = frame.targets_[next].image_;
    saved.Append(frame, 0, capture, false);
    Expect(
        next == saved.Sample(frame, capture) && frame.targets_.size() == 2 && spare != published,
        "Repeated saves did not share one unpublished image");
    saved.Finish(frame, false, true);
    Expect(
        saved.Published(capture)->published_.image_ == published,
        "Failed save overwrote a published checkpoint");

    const auto preview = stage(true);
    Expect(!frame.targets_[preview].image_, "Read-only export used a published capture's image");
    saved.Finish(frame, true, false);
    Expect(
        saved.Published(capture)->published_.image_ == published,
        "Preview published a replacement checkpoint");

    static_cast<void>(stage(false));
    saved.Finish(frame, true, false);
    const auto reused = stage(false);
    Expect(
        frame.targets_[reused].image_ == published && frame.targets_[reused].initialized_,
        "Compatible saves did not rotate their retained attachments");
    saved.Finish(frame, true, false);
    const auto resized = stage(false, {46, 19});
    Expect(
        frame.targets_[resized].size_ == PixelSize{46, 19} && !frame.targets_[resized].initialized_,
        "Save reused an incompatible attachment");
    saved.Finish(frame, true, false);
}

/**
 * @brief Verify retained color, alpha, dimensions, PNG export and reusing an HDR checkpoint.
 * @param renderer Native backend that owns the save attachments.
 */
void TestSavePass(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{32, 16};
    const PostCapture   checkpoint;
    const PostCapture   sameHandle = checkpoint;
    Expect(!renderer.HasCapture(checkpoint), "An unsaved checkpoint appeared initialized");
    bool refusedUnsaved = false;
    try {
        static_cast<void>(renderer.CaptureToImage(checkpoint));
    } catch (const std::logic_error&) {
        refusedUnsaved = true;
    }
    Expect(refusedUnsaved, "Reading a capture before its first save did not fail");
    Canvas2D canvas;
    canvas.FillRect({0, 0, 32, 16}, {1, 0.25f, 0.5f, 0.5f});
    CanvasView view{canvas};
    view.SetPostEffects({PostEffect::Save(checkpoint)});
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({});
    ExpectPixel(renderer.RenderToImage(view, size), 4, 4, {128, 32, 64, 128});
    const auto initial = renderer.CaptureToImage(sameHandle);
    Expect(
        initial.size_ == size && renderer.HasCapture(sameHandle), "A saved View lost its extent");
    ExpectPixel(initial, 4, 4, {128, 32, 64, 128});

    canvas = {};
    canvas.FillRect({0, 0, 32, 16}, {0, 1, 0, 1});
    view.SetPostEffects(
        {PostEffect::Save(checkpoint),
         PostEffect::Colorify(1, 0, 0),
         PostEffect::TextureOverlay(checkpoint)});
    renderer.UpdateView(view, size);
    const auto png = std::filesystem::temp_directory_path() /
                     ("nxr-save-" + std::to_string(std::random_device{}()) + ".png");
    renderer.SavePng(view, png);
    const auto preview = Texture::Load(png);
    ExpectPixel(preview->GetImage(), 4, 4, {0, 255, 0, 255});
    Expect(
        renderer.CaptureToImage(checkpoint).pixels_ == initial.pixels_,
        "PNG preview replaced its producer's saved snapshot");
    renderer.SavePng(checkpoint, png);
    const auto saved = Texture::Load(png);
    std::filesystem::remove(png);
    ExpectPixel(saved->GetImage(), 4, 4, {255, 64, 128, 128});

    // A successful composition publishes the new snapshot and keeps working dimensions on resize.
    ExpectPixel(renderer.ComposeToImage(view, size), 4, 4, {0, 255, 0, 255});
    ExpectPixel(renderer.CaptureToImage(checkpoint), 4, 4, {0, 255, 0, 255});
    constexpr PixelSize larger{46, 19};
    static_cast<void>(renderer.RenderToImage(view, larger));
    Expect(
        renderer.CaptureToImage(checkpoint).size_ == larger, "A saved View did not follow resize");
    const ViewGroup blank;
    renderer.SetPostEffects({PostEffect::TextureOverlay(checkpoint)});
    ExpectPixel(renderer.RenderToImage(blank, {64, 32}), 4, 4, {0, 255, 0, 255});
    renderer.SetPostEffects({});

    // GPU consumption sees the original highlight value. Its byte readback alone clamps it.
    canvas = {};
    canvas.FillRect({0, 0, 32, 16}, {2, 0.5f, 0.125f, 1});
    view.SetPostEffects({});
    PostCapture display;
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::REINHARD});
    renderer.SetPostEffects(
        {PostEffect::Save(checkpoint),
         PostEffect::BrightnessContrast(-1, 0),
         PostEffect::TextureOverlay(checkpoint),
         PostEffect::OUTPUT,
         PostEffect::Save(display)});
    const auto hdr = renderer.RenderToImage(view, size);
    ExpectPixel(hdr, 4, 4, {170, 85, 28, 255});
    ExpectPixel(renderer.CaptureToImage(checkpoint), 4, 4, {255, 128, 32, 255});
    Expect(
        renderer.CaptureToImage(display).pixels_ == hdr.pixels_,
        "Saving after Output changed the display pixels");

    // The same allocation is written twice before its latest contents are read back.
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::REINHARD, .srgb_ = true});
    renderer.SetPostEffects(
        {PostEffect::OUTPUT,
         PostEffect::Save(display),
         PostEffect::Save(display),
         PostEffect::BrightnessContrast(0.0625f, 0)});
    const auto adjusted = renderer.RenderToImage(view, size);
    const auto encoded  = renderer.CaptureToImage(display);
    ExpectPixel(encoded, 4, 4, {213, 156, 94, 255});
    Expect(
        ReadPixel(adjusted, 4, 4)[0] > ReadPixel(encoded, 4, 4)[0] + 10,
        "The last effect changed the checkpoint written before it");
    renderer.SavePng(display, png);
    std::array<char, 4> chunk{};
    {
        std::ifstream input{png, std::ios::binary};
        input.seekg(37);
        input.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    }
    std::filesystem::remove(png);
    Expect(
        std::string_view{chunk.data(), chunk.size()} == "sRGB",
        "Saving an encoded checkpoint discarded the PNG transfer tag");
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
}

/**
 * @brief Build an atlas of raw, processed, restored and final pictures to compare with Three.js.
 * @param renderer Backend under comparison.
 * @return Individual checkpoints stacked vertically in draw order.
 */
XOS::Nerion::Image CaptureSavePass(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize size{64, 48};
    Canvas2D            canvas;
    canvas.FillRect({0, 0, 64, 48}, {32.f / 255, 64.f / 255, 96.f / 255, 1});
    canvas.FillRect({5, 4, 21, 13}, {192.f / 255, 32.f / 255, 17.f / 255, 1});
    canvas.FillRect({30, 24, 27, 18}, {16.f / 255, 160.f / 255, 192.f / 255, 1});
    const CanvasView  view{canvas};
    const PostCapture raw, bright, restored;
    renderer.SetOutputTransform({});
    renderer.SetPostEffects(
        {PostEffect::Save(raw),
         PostEffect::BrightnessContrast(0.125f, 0),
         PostEffect::Save(bright),
         PostEffect::TextureOverlay(raw),
         PostEffect::Save(restored),
         PostEffect::BrightnessContrast(-0.0625f, 0)});
    const auto final = renderer.RenderToImage(view, size);
    renderer.SetPostEffects({});
    const auto rawImage      = renderer.CaptureToImage(raw);
    const auto brightImage   = renderer.CaptureToImage(bright);
    const auto restoredImage = renderer.CaptureToImage(restored);
    Expect(
        rawImage.pixels_ == restoredImage.pixels_ && rawImage.pixels_ != brightImage.pixels_,
        "A later effect changed a Save checkpoint or its texture overlay was applied too late");
    Image atlas{
        {size.width_, 4 * size.height_},
        {}
    };
    for (const auto* image : {&rawImage, &brightImage, &restoredImage, &final}) {
        atlas.pixels_.insert(atlas.pixels_.end(), image->pixels_.begin(), image->pixels_.end());
    }
    return atlas;
}

/**
 * @brief Verify two retained inputs, nested scratch lifetimes and premultiplied coverage.
 * @param renderer Native device used for composition.
 */
void TestTransition(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{32, 24};
    Canvas2D            from, middle, to;
    from.FillRect({0, 0, 32, 24}, {1, 0, 0, 0.5f});
    middle.FillRect({0, 0, 32, 24}, {0, 1, 0, 0.5f});
    to.FillRect({0, 0, 32, 24}, {0, 0, 1, 0.5f});
    TransitionView inner{CanvasView{from}, CanvasView{middle}};
    inner.SetProgress(0.5f);
    TransitionView outer{std::move(inner), CanvasView{to}};
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.UpdateView(outer, kSize);
    ExpectPixel(renderer.ComposeToImage(outer, kSize), 8, 8, {64, 64, 0, 128});
    outer.SetProgress(0.5f);
    ExpectPixel(renderer.ComposeToImage(outer, kSize), 8, 8, {32, 32, 64, 128});
    outer.SetProgress(1);
    ExpectPixel(renderer.ComposeToImage(outer, kSize), 8, 8, {0, 0, 128, 128});

    // A hard edge has defined behavior even when the mask exactly equals the cutoff.
    auto mask = std::make_shared<const Texture>(Image{
        2, 1, {0, 0, 0, 255, 255, 255, 255, 255}
    });
    outer.SetMask(std::move(mask), 0);
    outer.SetProgress(0.5f);
    const auto wipe = renderer.ComposeToImage(outer, kSize);
    ExpectPixel(wipe, 4, 8, {64, 64, 0, 128});
    ExpectPixel(wipe, 27, 8, {0, 0, 128, 128});
    outer.SetFilters({ViewFilter::Opacity(0.5f)});
    ExpectPixel(renderer.ComposeToImage(outer, kSize), 4, 8, {32, 32, 0, 64});
    const auto png = std::filesystem::temp_directory_path() /
                     ("nxr-transition-" + std::to_string(std::random_device{}()) + ".png");
    renderer.SavePng(outer, png);
    const auto exported = Texture::Load(png);
    std::filesystem::remove(png);
    Expect(exported->GetImage().size_ == kSize, "Transition PNG lost its arranged extent");

    // Sequential sibling wipes share three extent-compatible scratch slots.
    ViewGroup group;
    auto&     left  = group.Add(TransitionView{CanvasView{from}, CanvasView{to}});
    auto&     right = group.Add(TransitionView{CanvasView{middle}, CanvasView{to}});
    left.SetBounds({0, 0, 32, 24});
    right.SetBounds({32, 0, 32, 24});
    left.SetProgress(0.5f);
    right.SetProgress(0.5f);
    Detail::Compositor compositor;
    const auto&        plan = compositor.Build(group, {64, 24}, 1, {});
    Expect(
        plan.post_process_scratch_.size() == 3 && plan.occupied_scratch_.empty(),
        "Sibling transitions did not recycle their intermediate attachments");
    const auto siblings = renderer.RenderToImage(group, {64, 24});
    ExpectPixel(siblings, 8, 8, {64, 0, 64, 128});
    ExpectPixel(siblings, 40, 8, {0, 64, 64, 128});
#if defined(NXR_HAS_SKIA)
    if (renderer.SupportsSkia()) {
        TransitionView mixed{CanvasView{from}, SkiaView{[](SkCanvas& canvas) {
                                 SkPaint paint;
                                 paint.setColor4f({0, 1, 0, 0.5f});
                                 canvas.drawRect(SkRect::MakeWH(32, 24), paint);
                             }}};
        mixed.SetProgress(0.5f);
        ExpectPixel(renderer.RenderToImage(mixed, kSize), 8, 8, {64, 64, 0, 128}, 1);
    }
#endif
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    std::cout << "Transition retained endpoints, nested targets, wipe and alpha passed\n";
}

/**
 * @brief Capture the same two independent camera views as the r187 RenderTransitionPass fixture.
 * @param renderer Device under test.
 * @return Five-row atlas covering endpoints, crossfade, and soft wipes.
 */
XOS::Nerion::Image CaptureTransition(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kSize{64, 48};
    Scene               from, to;
    from.background_ = Color{0.125f, 0.25f, 0.5f, 1};
    to.background_   = Color{0.5f, 0.375f, 0.125f, 1};
    auto fromBox     = std::make_shared<Mesh>(
        Geometry::Box(1.5f, 1, 0.25f),
        MeshBasicMaterial{
            Color{0.875f, 0.375f, 0.25f, 1}
    });
    fromBox->position_.Set(-0.625f, 0.375f, 0);
    from.Add(std::move(fromBox));
    auto toBox = std::make_shared<Mesh>(
        Geometry::Box(1.25f, 1.5f, 0.25f),
        MeshBasicMaterial{
            Color{0.25f, 0.75f, 0.5f, 1}
    });
    toBox->position_.Set(0.625f, -0.25f, 0);
    to.Add(std::move(toBox));
    OrthographicCamera first{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    OrthographicCamera second{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    first.position_.z_ = 4;
    second.position_.Set(0.25f, 0, 4);
    second.LookAt(0.25f, 0, 0);

    // An asymmetric mask lets the fixture detect row orientation and nearest-sampling mistakes.
    constexpr std::array<std::uint8_t, 16> kRed{
        14, 93, 183, 247, 50, 130, 208, 27, 219, 165, 76, 110, 91, 243, 35, 152};
    Image maskImage{
        {4, 4},
        {}
    };
    for (const auto red : kRed) {
        maskImage.pixels_.insert(maskImage.pixels_.end(), {red, 0, 0, 255});
    }
    constexpr TextureSampling kNearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    const auto mask =
        std::make_shared<const Texture>(std::move(maskImage), TextureColorSpace::LINEAR, kNearest);
    renderer.SetOutputTransform({.linear_hdr_ = true});
    TransitionView view{
        SceneView{from,  first},
        SceneView{  to, second}
    };
    renderer.UpdateView(view, kSize);
    Image atlas{
        {kSize.width_, 5 * kSize.height_},
        {}
    };
    for (const auto progress : {0.0f, 0.3125f, 0.53f, 0.72f, 1.0f}) {
        view.SetProgress(progress);
        view.SetMask(progress >= 0.53f ? mask : nullptr, 0.17f);
        const auto image = renderer.ComposeToImage(view, kSize);
        atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    renderer.SetOutputTransform({});
    return atlas;
}

/**
 * @brief Compare seeded strong, weak, bypass and forced GlitchPass frames against Three.js.
 * @param renderer Device under test, with both View and frame effect stacks available.
 * @return Top-down atlas of the source and six representative output frames.
 */
XOS::Nerion::Image CaptureGlitch(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{96, 48};
    constexpr std::array kFrames{0, 1, 60, 135, 136, 137};
    Canvas2D             canvas;
    for (int y = 0; y < kSize.height_; y += 8) {
        for (int x = 0; x < kSize.width_; x += 8) {
            const int column = x / 8;
            const int row    = y / 8;
            canvas.FillRect(
                {float(x), float(y), 8, 8},
                {float((29 * column + 53 * row + 17) % 211) / 255,
                 float((71 * column + 37 * row + 23) % 197) / 255,
                 float((13 * column + 89 * row + 41) % 223) / 255,
                 1});
        }
    }
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    CanvasView view{canvas};
    const auto base = renderer.RenderToImage(view, kSize);
    Image      atlas{
             {kSize.width_, kSize.height_ * (int(kFrames.size()) + 1)},
             base.pixels_
    };
    view.SetPostEffects({PostEffect::Glitch()});
    for (int frame = 0; frame <= kFrames.back(); ++frame) {
        if (frame == 136) {
            // Toggle the same stage so its random sequence continues through goWild.
            view.SetPostEffects({PostEffect::Glitch({.go_wild_ = true})});
        }
        const auto image = renderer.ComposeToImage(view, kSize);
        if (std::ranges::find(kFrames, frame) != kFrames.end()) {
            Expect(
                (image.pixels_ == base.pixels_) == (frame == 60),
                "Glitch applied the wrong active or bypass schedule");
            atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
        }
    }
    // A fresh final-frame stack at the same seed starts on the same burst as the View stack.
    view.SetPostEffects({});
    renderer.SetPostEffects({PostEffect::Glitch()});
    const auto finalBurst = renderer.ComposeToImage(view, kSize);
    Expect(
        std::ranges::equal(
            finalBurst.pixels_,
            std::span{atlas.pixels_}.subspan(base.pixels_.size(), base.pixels_.size())),
        "Glitch playback leaked between View and final frame scopes");
    renderer.SetPostEffects({});

    // Snow creates coverage on transparent input. Its RGB must be premultiplied by that coverage.
    renderer.SetTransparentBackground(true);
    Canvas2D   emptyCanvas;
    CanvasView empty{emptyCanvas};
    empty.SetPostEffects({PostEffect::Glitch()});
    const auto  transparent = renderer.RenderToImage(empty, kSize);
    std::size_t visible     = 0;
    for (std::size_t i = 0; i < transparent.pixels_.size(); i += 4) {
        const auto alpha    = transparent.pixels_[i + 3];
        const auto red      = transparent.pixels_[i];
        const auto expected = int(std::lround(float(alpha) * alpha / 255));
        Expect(
            std::abs(int(red) - expected) <= 1 && red == transparent.pixels_[i + 1] &&
                red == transparent.pixels_[i + 2],
            "Glitch snow did not use premultiplied alpha");
        visible += alpha > 0;
    }
    Expect(visible > transparent.pixels_.size() / 8, "Glitch lost snow coverage");
    renderer.SetTransparentBackground(false);
    renderer.ResetPostProcessingHistory();
    std::cout << "Glitch burst, idle, goWild and independent scope passed\n";
    return atlas;
}

/**
 * @brief Capture a sequence of moving color blocks and their decaying trails.
 * @param renderer Device running the same scripted frame sequence.
 * @param viewEffect Whether to apply the recurrence within the View stack rather than the frame.
 * @return Contact sheet of six selected frames in playback order.
 */
XOS::Nerion::Image CaptureAfterimage(XOS::Nerion::Isolated& renderer, bool viewEffect) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{96, 64};
    constexpr std::array kFrames{0, 2, 4, 8, 11, 15};
    constexpr Color      kBackground{7.0f / 255, 12.0f / 255, 18.0f / 255, 1};
    constexpr Color      kOrange{241.0f / 255, 137.0f / 255, 22.0f / 255, 1};
    constexpr Color      kCyan{36.0f / 255, 199.0f / 255, 235.0f / 255, 1};
    Canvas2D             canvas;
    CanvasView           view{canvas};
    if (viewEffect) {
        view.SetPostEffects({PostEffect::Afterimage(0.72f)});
    } else {
        renderer.SetPostEffects({PostEffect::Afterimage(0.72f)});
    }
    Image atlas{
        {kSize.width_, kSize.height_ * int(kFrames.size())},
        {}
    };
    for (int number = 0; number <= kFrames.back(); ++number) {
        canvas = {};
        canvas.FillRect({0, 0, kSize.width_, kSize.height_}, kBackground);
        if (number < 7) {
            canvas.FillRect(
                {float(5 + number * 12), float(12 + (number % 2) * 6), 15, 12}, kOrange);
            canvas.FillRect({float(78 - number * 10), 40, 12, 10}, kCyan);
        }
        const auto frame = renderer.RenderToImage(view, kSize);
        if (std::ranges::find(kFrames, number) != kFrames.end()) {
            atlas.pixels_.insert(atlas.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
        }
    }
    renderer.SetPostEffects({});
    renderer.ResetPostProcessingHistory();
    return atlas;
}

/**
 * @brief Capture HDR additive overlap before and after coverage saturates.
 * @param renderer Backend used for the retained HDR scene and final tone-mapping pass.
 * @return Reinhard output with uncovered, single-layer, and overlapping pixels.
 */
XOS::Nerion::Image CaptureAdditiveOutput(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;

    /*
     * Each layer covers three quarters of a pixel. Together their HDR alpha
     * exceeds one while the framebuffer must keep the full sum of their emitted color.
     */
    constexpr PixelSize kSize{32, 16};
    Scene               scene;
    OrthographicCamera  camera{-1, 1, 0.5f, -0.5f, 0.1f, 10};
    camera.position_.z_ = 2;
    const auto   plane  = Geometry::Plane(1, 0.75f);
    MeshMaterial material{
        MeshBasicMaterial{{0.5f, 0.25f, 0.125f, 1}, {}, 0.75f, true}
    };
    material.blending_                                     = MaterialBlendMode::ADDITIVE;
    material.depth_write_override_                         = false;
    scene.CreateChild<Mesh>(plane, material)->position_.x_ = -0.25f;
    scene.CreateChild<Mesh>(plane, material)->position_.x_ = 0.25f;
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(true);
    renderer.SetOutputTransform({ToneMapping::REINHARD, 1, false});
    auto rendered = renderer.RenderToImage(SceneView{scene, camera}, kSize);
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    return rendered;
}

/**
 * @brief Verify HDR values, sRGB encoding and alpha survive the final output pass.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestOutputTransform(XOS::Nerion::Isolated& renderer) {
    const XOS::Nerion::ViewGroup empty;
    renderer.SetClearColor({2, 0.5f, 0, 0.5f});
    renderer.SetOutputTransform({XOS::Nerion::ToneMapping::REINHARD, 1, false});
    ExpectPixel(renderer.RenderToImage(empty, {4, 4}), 1, 1, {85, 43, 0, 128});

    // An HDR View keeps its highlight until the alpha composite even without tone mapping.
    XOS::Nerion::Scene bright;
    bright.Add(std::make_shared<XOS::Nerion::Mesh>(
        XOS::Nerion::Geometry::Box(20, 20, 1),
        XOS::Nerion::MeshBasicMaterial{
            {2, 0, 0, 1}
    }));
    const XOS::Nerion::PerspectiveCamera camera;
    XOS::Nerion::ViewGroup               layers;
    layers.Add(XOS::Nerion::SceneView{bright, camera}).SetFilters({XOS::Nerion::ViewFilter::Opacity(0.25f)});
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});
    ExpectPixel(renderer.RenderToImage(layers, {16, 16}), 8, 8, {64, 0, 0, 255});
    renderer.SetOutputTransform({.linear_hdr_ = true});
    renderer.UpdateView(layers, {16, 16});
    ExpectPixel(renderer.ComposeToImage(layers, {16, 16}), 8, 8, {128, 0, 0, 255});

    // Reuse an HDR input while the destination switches to linear RGBA8.
    renderer.SetOutputTransform({});
    ExpectPixel(renderer.ComposeToImage(layers, {16, 16}), 8, 8, {128, 0, 0, 255});
    renderer.UpdateView(layers, {16, 16});
    renderer.SetOutputTransform({.linear_hdr_ = true});
    ExpectPixel(renderer.ComposeToImage(layers, {16, 16}), 8, 8, {64, 0, 0, 255});

    // An HDR intermediate is required for ACES to distinguish the two highlights.
    renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
    renderer.SetClearColor({1, 1, 1, 1});
    const auto lower = renderer.RenderToImage(empty, {4, 4});
    renderer.SetClearColor({4, 4, 4, 1});
    const auto higher = renderer.RenderToImage(empty, {4, 4});
    Expect(
        ReadPixel(higher, 1, 1)[0] > ReadPixel(lower, 1, 1)[0] + 10,
        "Tone mapping lost HDR highlights");

    renderer.SetOutputTransform({XOS::Nerion::ToneMapping::NONE, 1, true});
    renderer.SetClearColor({0.25f, 0.25f, 0.25f, 1});
    ExpectPixel(renderer.RenderToImage(empty, {4, 4}), 1, 1, {137, 137, 137, 255});
    renderer.SetTransparentBackground(true);
    ExpectPixel(renderer.RenderToImage(empty, {4, 4}), 1, 1, {0, 0, 0, 0});
    renderer.SetTransparentBackground(false);

    // The RGB operators see the same straight HDR color at full and half coverage.
    for (const auto curve :
         {XOS::Nerion::ToneMapping::LINEAR,
          XOS::Nerion::ToneMapping::CINEON,
          XOS::Nerion::ToneMapping::AGX,
          XOS::Nerion::ToneMapping::NEUTRAL}) {
        renderer.SetOutputTransform({curve, 0.75f, true});
        renderer.SetClearColor({2, 0.5f, 0.125f, 1});
        const auto opaque = ReadPixel(renderer.RenderToImage(empty, {4, 4}), 1, 1);
        Expect(opaque[0] > opaque[1] && opaque[1] > opaque[2], "Tone mapping lost channel order");
        renderer.SetClearColor({2, 0.5f, 0.125f, 0.5f});
        ExpectPixel(
            renderer.RenderToImage(empty, {4, 4}),
            1,
            1,
            {(opaque[0] + 1) / 2, (opaque[1] + 1) / 2, (opaque[2] + 1) / 2, 128},
            1);

        renderer.SetOutputTransform({curve, 0, true});
        ExpectPixel(renderer.RenderToImage(empty, {4, 4}), 1, 1, {0, 0, 0, 128}, 0);
    }
    const auto additive = CaptureAdditiveOutput(renderer);
    ExpectPixel(additive, 1, 8, {0, 0, 0, 0}, 0);
    ExpectPixel(additive, 8, 8, {64, 38, 21, 191}, 1);
    ExpectPixel(additive, 16, 8, {109, 70, 40, 255}, 1);
    renderer.SetOutputTransform({});
}

#if defined(NXR_HAS_SKIA)
/**
 * @brief Composite retained HDR Skia and scene layers before applying Reinhard and output alpha.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestHdrSkia(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    const PixelSize size{16, 16};
    const SkiaView  view;
    const auto paintHud = [](SkCanvas& canvas) {
        SkPaint    paint;
        const auto space = SkColorSpace::MakeSRGBLinear();
        paint.setColor4f({4, 0.5, 0, 0.5}, space.get());
        canvas.drawPaint(paint);
    };
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({ToneMapping::REINHARD, 1, false});
    renderer.Draw(view, paintHud, size);
    ExpectPixel(renderer.ComposeToImage(view, size), 8, 8, {170, 51, 0, 255});
    renderer.SetTransparentBackground(true);
    ExpectPixel(renderer.ComposeToImage(view, size), 8, 8, {102, 43, 0, 128});

    // The scene and HUD overlap on one side. The other side shows the same HUD over transparent
    // pixels, so the check also detects an output curve applied to premultiplied RGB.
    constexpr PixelSize      frame{24, 16};
    constexpr float          pixelRatio = 2;
    Scene                    scene;
    const PerspectiveCamera camera;
    const auto mesh = std::make_shared<Mesh>(
        Geometry::Box(20, 20, 1),
        MeshBasicMaterial{
            {0, 0, 2, 1}
    });
    scene.Add(mesh);
    ViewGroup root;
    auto&     sceneView = root.Add(SceneView{scene, camera});
    sceneView.SetBounds({0, 0, 8, 8});
    auto& hud = root.Add(SkiaView{});
    hud.SetBounds({4, 2, 8, 6});
    renderer.UpdateView(root, frame, pixelRatio);
    renderer.Draw(hud, paintHud, {16, 12}, pixelRatio);
    const auto composite = renderer.ComposeToImage(root, frame, pixelRatio);
    ExpectPixel(composite, 2, 6, {0, 0, 170, 255});
    ExpectPixel(composite, 10, 6, {170, 51, 128, 255});
    ExpectPixel(composite, 20, 6, {102, 43, 0, 128});
    ExpectPixel(composite, 20, 1, {0, 0, 0, 0});

    // Updating the scene writes new HDR pixels under the exact same retained HUD.
    mesh->material_ = MeshBasicMaterial{
        {0, 0, 0.5f, 1}
    };
    renderer.UpdateView(root, frame, pixelRatio);
    const auto updated = renderer.ComposeToImage(root, frame, pixelRatio);
    ExpectPixel(updated, 10, 6, {170, 51, 51, 255});
    ExpectPixel(updated, 20, 6, {102, 43, 0, 128});
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    std::cout << "HDR Skia and 3D composition, retained updates and output alpha passed\n";
}
#endif

}  // namespace

/**
 * @brief Select the backend, run the same image tests and report the first failure.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments including the program name.
 * @return Zero when the run completes successfully, or a nonzero exit status on failure.
 */
int main(int argc, char** argv) {
    try {
        // Selects one backend for this whole image regression run.
        XOS::Nerion::IsolatedOptions options;
        // Optional path for the diagnostic PPM image.
        std::filesystem::path output;
        // RGB encoding for the selected Three.js comparison scene, if requested.
        std::optional<XOS::Nerion::TextureColorSpace> referenceColorSpace;
        // Select the standard and Phong reference scene instead of the existing unlit fixtures.
        bool litReference = false;
        // Select the perspective or orthographic Matcap reference.
        std::optional<bool> matcapReference;
        // Capture multiple lights over default and sampled Toon ramps.
        bool toonReference = false;
        // Select the matched Three.js Lambert material fixture.
        bool lambertReference = false;
        // Capture the three legacy environment blend modes and scene irradiance controls.
        bool classicEnvironment = false;
        bool basicEnvironment   = false;
        // Capture multiple directional indirect lights and independent Phong inputs.
        bool hemisphereLighting = false;
        // Capture generated and directly authored diffuse lighting probes.
        bool lightProbe = false;
        // Select one stock fog model and its corresponding camera.
        std::optional<bool> fogReference;
        // Capture per-light inverse distance, cutoff and cone attenuation.
        bool punctualDecay = false;
        bool rectAreaLight = false;
        // Select the initial or updated realtime cube reference.
        std::optional<unsigned> cubeCapture;
        // Select a linear PBR reflection frame baked from the cube capture.
        std::optional<unsigned> cubeEnvironment;
        // Exercise the 256-texel convolution in addition to the usual smaller probe fixture.
        bool cubeEnvironmentLarge = false;
        // Measure warm cube updates with the same fixed browser fixture.
        bool cubeEnvironmentBenchmark = false;
        /*
         * Compare queued updates for multiple raw cube and filtered environment Views.
         */
        bool cubeViews = false;
        // Capture two viewing positions with and without the local environment box.
        bool environmentBox = false;
        // Measure diffuse history while moving the camera over a fixed world surface.
        bool indirectHistory = false;
        // Compare off-camera morph and skin blockers against rigid equivalents.
        bool deformedWorldVisibility = false;
        // Compare a dense occluder's aperture and motion with equivalent sparse geometry.
        bool denseWorldVisibility = false;
        bool denseWorldTiming     = false;
        // Verify and capture diffuse transport through off-camera surfaces.
        bool worldDiffuseBounces = false;
        bool diffuseRelayDetail  = false;
        // Time the same transport without readback after validating the captures.
        bool worldDiffuseTiming = false;
        // Compare specular reflection stability during a fixed camera pan.
        bool reflectionHistory = false;
        bool worldReflections = false;
        // Compare directly illuminated world proxies with equivalent authored radiance.
        bool litWorldReflections = false;
        bool assetLifetimes = false;
        // Select the glTF clearcoat reference and its independent lighting modes.
        std::optional<bool> clearcoatReference;
        // Capture glTF brushed materials under direct or environment light.
        std::optional<bool> anisotropyReference;
        // Capture the glTF thin-film fixture in direct and environment light.
        std::optional<bool> iridescenceReference;
        // Capture the glTF fabric fixture under a grazing light or studio IBL.
        std::optional<bool> sheenReference;
        // Capture independent diffuse roughness and bump textures under direct light or IBL.
        std::optional<bool> roughDiffuseReference;
        bool                roughDiffuseGlb = false;
        // Capture wavelength-dependent glass or its single-IOR control.
        std::optional<bool> dispersionReference;
        // Capture coverage modes and winding on the pinned unlit glTF fixture.
        bool unlitAlphaReference = false;
        // Capture the rest pose or the skinned morph pose of the glTF COLOR_0 fixture.
        std::optional<unsigned> vertexColorReference;
        // Select authored opacity or a 0.5 root fade in the glTF texture-coordinate fixture.
        std::optional<unsigned> uvReference;
        // Capture the Khronos rotation for the specification-corrected reference.
        bool khronosUv = false;
        // Exercise Vulkan enumeration, command completion, and color readback independently.
        bool                  vulkanSmoke = false;
        bool                  highQualityCheck = false;
        bool                  skiaViews = false;
        std::filesystem::path materialLightRoom;
        /*
         * Optional linear panorama shared with the reference scene.
         */
        std::filesystem::path materialLightIbl;
        /*
         * Keep the native realtime preset and progressive stills independently measurable.
         */
        bool materialLightHigh = true;
        bool materialLightTaa  = false;
        /*
         * Pair each explicit fixture with its panorama requirement in argument order.
         */
        std::vector<std::pair<std::filesystem::path, bool>> lightingCases;
        std::filesystem::path cubeAoRoom;
        bool                  cubeAoOpen = false;
        bool                  fxaaCapture = false;
        bool                  fxaaViewCapture = false;
        bool                  smaaCapture = false;
        bool                  lutCapture  = false;
        bool                  textureOverlayCapture = false;
        bool                  cubeTextureCapture = false;
        bool                  renderPixelatedCapture = false;
        bool                  outlineCapture = false;
        bool                  frustumBench = false;
        bool                  indirectBench = false;
        bool                  indirectShadowCulling = false;
        std::optional<bool>   indirectCullingEmitters;
        std::optional<bool>   halftoneCapture;
        bool                  lodCapture = false;
        // Capture the stitched perspective and orthographic camera grids.
        bool                  cameraViewOffset = false;
        bool                  cameraFraming = false;
        // Capture global half-space clipping for both camera projections.
        bool                  clippingPlanes = false;
        // Capture the camera and shadow tests for material clipping.
        bool                  materialClipping = false;
        // Capture the four-sample material coverage fixture.
        bool                  alphaToCoverage = false;
        bool                  alphaHash       = false;
        bool                  normalAlphaHash = false;
        bool                  basicMaps = false;
        /*
         * Capture classic and layered material maps, including their shadow and glass paths.
         */
        bool                  litSurfaceMaps = false;
        bool                  sceneOverride = false;
        bool                  materialGroups = false;
        bool                  morphColors = false;
        bool                  instanceMorphs = false;
        /*
         * Save the full-range opaque shadow fixture for cross-backend comparison.
         */
        bool                  opaqueShadowInstances = false;
        bool                  morphCullingBench = false;
        bool                  denseMorphBench = false;
        bool                  denseMorphProfile = false;
        bool                  drawRange = false;
        bool                  nativePrimitiveRanges = false;
        bool                  drawRangeBench = false;
        bool                  pointCullingBench = false;
        bool                  pointCapture = false;
        // Choose the authored or animated glTF point fixture pose for a WebGL comparison.
        std::optional<unsigned> gltfPointCapture;
        std::string_view        gltfPointFile = "gltf-points.gltf";
        // Select a frame from zero through two for the GLTFLoader morph comparison.
        std::optional<unsigned> gltfPointMorphCapture;
        bool                    pointMorphGlb = false;
        // Select a front or rear topology reference frame and its glTF container.
        std::optional<unsigned> gltfTriangleModesCapture;
        bool                    triangleModesGlb = false;
        std::optional<unsigned> gltfLineCapture;
        // Select an imported punctual lighting pose and container for the reference renderer.
        std::optional<unsigned> gltfPunctualCapture;
        bool                    gltfPunctualGlb = false;
        // Select one imported camera shot and its input container for browser comparison.
        std::optional<unsigned> gltfCameraCapture;
        // Capture a rest or animated meshopt fixture from the explicitly selected container.
        std::optional<unsigned> meshoptCapture;
        std::string_view        meshoptFixture = "meshopt-khr.glb";
        // Pick a Draco container and sample its rest or deformed pose.
        std::optional<unsigned> dracoCapture;
        std::string_view        dracoFixture = "gltf-draco.glb";
        bool basisCapture = false;
        // Capture the WebP fixture or the optional Three.js Bath Day model.
        std::string_view webpFixture;
        std::filesystem::path webpBath;
        // Capture the optional Forest House GLB with both AVIF textures and Draco meshes.
        std::filesystem::path avifForest;
        // Use the matched front or rear orthographic view of the Khronos normal map fixture.
        std::filesystem::path normalTangent;
        bool normalTangentBack = false;
        bool normalTangentIbl = false;
        std::optional<unsigned> instancingCapture;
        std::optional<unsigned> materialVariantCapture;
        std::optional<unsigned> animationBlendCapture;
        bool                    animationAdditiveCapture = false;
        bool instancingGlb = false;
        bool meshInstanceBench = false;
        bool pbrPipelineReuse = false;
        bool                    gltfCameraGlb = false;
        bool                    linesGlb = false;
        bool                    wideLinesCapture = false;
        bool                    gaussianCapture = false;
        // Optional real asset for the fixed-pose WebGL comparison.
        std::filesystem::path   gaussianReference;
        // Asset for continuously changing camera workloads.
        std::filesystem::path   gaussianOrbitBench;
        bool                    gaussianOrbitCompletion = false;
        bool                    gaussianHdr = false;
        std::size_t             wideLineBench{};
        unsigned                worldLineBands{};
        bool                    wideLineCullBench{};
        bool                    wireframeCapture = false;
        bool                    shadowMaterialCapture = false;
        bool                    depthMaterialCapture = false;
        bool                    spriteCapture = false;
        bool                    renderOrderCapture = false;
        bool                    materialBlendingCapture = false;
        bool                    depthControlsCapture = false;
        bool                    depthFunctionsCapture = false;
        bool                    colorWriteCapture = false;
        bool                    polygonOffsetCapture = false;
        bool                    customBlendingCapture = false;
        bool                    transparentFacesCapture = false;
        bool                    transmissionBackfacesCapture = false;
        bool                    materialSidesCapture = false;
        bool                    wideLineAntialiasCapture = false;
        std::optional<bool>     wideLineSpatialCapture;
        bool                    msaaCapture = false;
        bool                    hdrMsaaCoverage = false;
        bool                    ssaaCapture = false;
        bool                    taaCapture = false;
        bool                    fxaaInput        = false;
        bool                  hdrOutput   = false;
        // Export a contact sheet of the stock tone-mapping curves for browser comparison.
        bool toneMapping = false;
        /*
         * Save the additive HDR coverage fixture for cross-backend pixel comparisons.
         */
        bool hdrAdditiveOutput = false;
        // Capture the same temporal sequence in the View or the final frame scope.
        std::optional<bool>   afterimageCapture;
        bool                  glitchCapture = false;
        bool                  transitionCapture = false;
        std::optional<bool>   maskPrimitivesCapture;
        bool                  saveCapture = false;
        bool                  ssaoCapture = false;
        bool                  saoCapture = false;
        bool                  batchGuideCapture = false;
        bool                  sceneHelpersCapture = false;
        bool                  gtaoCapture = false;
        bool                  ssrCapture = false;
        bool                  planarCapture      = false;
        bool                  depthMirrorCapture = false;
        bool                  customShaderCapture = false;
        // Capture the native perspective or orthographic depth-of-field fixture.
        std::optional<bool>   bokehCapture;
        // Select the narrow or multicolor wide HDR reference fixture.
        std::optional<bool>   unrealBloomCapture;
        std::filesystem::path michelle;
        std::filesystem::path unlitModel;
        std::filesystem::path sambaShowcase;
        // Use the same reference light and camera as the pinned walking robot fixture.
        std::filesystem::path robot;
        // Capture the skin state beside a character image for the Three.js comparison.
        std::filesystem::path skinState;
        std::filesystem::path morphDemo;
        std::string_view      morph;
        // Optional real-world volume fixture captured without opening a window.
        std::filesystem::path dragon;
        std::filesystem::path dragonGallery;
        // Include metallic surfaces and cast shadows in the captured volume fixture.
        bool dragonStress = false;
        // Compare independently initialized renderers to catch unstable glass shading.
        bool                  dragonRepeat = false;
        bool                  glass        = true;
        float                 pose         = 0.45f;
        bool                  ibl          = false;
        unsigned              frostedGlassSamples = 0;
        std::optional<bool>   glassBenchmark;
        // An engaged path runs the HDR atlas check. A nonempty path also loads an authored JPEG.
        std::optional<std::filesystem::path> hdrAtlasCheck;
        bool hdrBackground = false;
        auto                  hdrResolution = XOS::Nerion::Environment::Resolution::AUTO;
        std::optional<float>  screenReflections;
        std::string_view      screenLighting;
        constexpr unsigned    kScreenHistoryFrames = 12;
        unsigned              screenHistoryFrames  = kScreenHistoryFrames;
        bool                  screenShadows        = true;
        bool                  screenFxaa           = false;
        std::filesystem::path fbx;
        // Capture one pose of the pinned native FBX blend-shape fixture.
        std::filesystem::path fbxMorph;
        // Capture a selected time from the pinned Samba FBX clip.
        std::filesystem::path fbxAnimation;
        // Local Wavefront model captured with the pinned material-comparison setup.
        std::filesystem::path obj;
        // Forest House uses the stock display transform and animated camera orbit.
        std::filesystem::path officialForestAsset;
        // Source files for the stock morph and glTF instance scenes.
        std::filesystem::path officialHorseAsset;
        // Located beside the original MTL library and JPEGs.
        std::filesystem::path officialObjAsset;
        std::filesystem::path officialHelmetAssets;
        // Replay the complete temporal history before exporting the original Afterimage frames.
        bool officialAfterimage = false;
        std::filesystem::path officialTextureFolder;
        bool                  rotateTexture = false;
        std::string_view      officialBuffer;
        std::filesystem::path officialCubeTexture;
        std::filesystem::path officialDynamicTexture;
        // Compare the stock 1,000 static Suzanne instances through a moving camera.
        std::filesystem::path officialInstancingAsset;
        bool officialDynamicStandalone = true;
        bool officialDynamicFullMatrices = false;
        // Control the stock Horse fixture and optional independent shadow and mixer diagnostics.
        std::filesystem::path officialMorphAsset;
        bool officialMorphShadows = true;
        bool officialMorphMixer = false;
        bool officialMorphStandalone = true;
        bool officialMorphCullCasters = true;
        bool                  officialRectArea = false;
        bool                  officialCameraArray = false;
        std::filesystem::path officialHelpers;
        std::optional<XOS::Nerion::test::OfficialMorph> officialMorph;
        std::filesystem::path                           morphExamples;
        std::filesystem::path officialTransmissionPanorama;
        // Stock examples directory for the animated Draco glass dish and its panorama.
        std::filesystem::path officialGltfTransmissionExamples;
        // Report the dish's Vulkan backdrop and display timestamps instead of frame latency.
        bool officialGltfTransmissionProfile = false;
        // Isolate Vulkan GPU stages from the regular whole-frame timing and image capture.
        bool officialTransmissionProfile = false;
        // Validate the per-object contour through the same native path as application scenes.
        bool objectOutlineCapture = false;
        // Compare the original multi-material glTF lamps from a pinned examples directory.
        std::optional<XOS::Nerion::test::OfficialGltfLamp> officialGltfLamp;
        // Select one of the original glTF examples illuminated by the room capture.
        std::optional<XOS::Nerion::test::OfficialGltfRoom> officialGltfRoom;
        bool officialGltfDispersionProfile = false;
        std::filesystem::path                              officialGltfExamples;
        // Capture or time the matching stock Soldier animation sequence.
        std::filesystem::path officialSoldierAsset;
        // The default multiple-animation page runs three independently animated clones.
        std::filesystem::path officialMultipleSoldiers;
        for (int i = 1; i < argc; ++i) {
            // Current command-line option.
            const std::string_view argument = argv[i];
            // Split the option chain to stay below MSVC's nested block limit.
            bool handled = true;
            if (argument == "--backend=d3d12") {
                options.backend_ = XOS::Nerion::Backend::D3D12;
            } else if (argument == "--backend=metal") {
                options.backend_ = XOS::Nerion::Backend::METAL;
            } else if (argument == "--backend=gles") {
                options.backend_ = XOS::Nerion::Backend::GLES;
            } else if (argument == "--backend=vulkan") {
                options.backend_ = XOS::Nerion::Backend::VULKAN;
            } else if (argument == "--vulkan-smoke") {
                options.backend_ = XOS::Nerion::Backend::VULKAN;
                vulkanSmoke      = true;
            } else if (argument.starts_with("--cube-ao=")) {
                cubeAoRoom = argument.substr(std::string_view{"--cube-ao="}.size());
                Expect(!cubeAoRoom.empty(), "The cube AO comparison requires an exported GLB");
            } else if (argument == "--cube-ao-open") {
                cubeAoOpen = true;
            } else if (argument.starts_with("--lighting-case=") ||
                       argument.starts_with("--lighting-hdr-case=")) {
                const auto path = argument.substr(argument.find('=') + 1);
                Expect(!path.empty(), "Each lighting case needs its GLB path");
                lightingCases.emplace_back(path, argument.starts_with("--lighting-hdr-case="));
            } else if (argument == "--material-light-taa") {
                materialLightTaa = true;
            } else if (argument == "--material-light-normal") {
                materialLightHigh = false;
            } else if (argument.starts_with("--material-light-ibl=")) {
                /*
                 * Require an explicit path so a stale panorama cannot change a black world.
                 */
                materialLightIbl = argument.substr(std::string_view{"--material-light-ibl="}.size());
                Expect(!materialLightIbl.empty(), "The environment requires an HDR path");
            } else if (argument.starts_with("--material-light-room=")) {
                materialLightRoom = argument.substr(std::string_view{"--material-light-room="}.size());
                Expect(!materialLightRoom.empty(), "The material-light room requires an exported GLB");
            } else if (argument == "--high-quality-check") {
                highQualityCheck = true;
            } else if (argument == "--skia-views") {
                skiaViews = true;
            } else if (argument.starts_with("--angle-dir=")) {
                options.angle_library_directory_ = argument.substr(12);
            } else if (argument == "--gles-linked") {
                options.gles_binding_ = XOS::Nerion::GlesBinding::LINKED;
            } else if (argument == "--gles-dynamic") {
                options.gles_binding_ = XOS::Nerion::GlesBinding::DYNAMIC;
            } else if (argument.starts_with("--output=")) {
                output = argument.substr(9);
            } else if (argument.starts_with("--official-gltf-avif=")) {
                officialForestAsset = argument.substr(argument.find('=') + 1);
                Expect(!officialForestAsset.empty(), "Official Forest House requires its GLB");
            } else if (argument == "--official-afterimage") {
                officialAfterimage = true;
            } else if (argument.starts_with("--official-obj=")) {
                officialObjAsset = argument.substr(argument.find('=') + 1);
                Expect(!officialObjAsset.empty(), "Official OBJ requires male02.obj");
            } else if (argument.starts_with("--official-horse=")) {
                officialHorseAsset = argument.substr(argument.find('=') + 1);
                Expect(!officialHorseAsset.empty(), "Official horse requires Horse.glb");
            } else if (argument.starts_with("--official-gltf-instancing=")) {
                officialHelmetAssets = argument.substr(argument.find('=') + 1);
                Expect(!officialHelmetAssets.empty(), "Official helmet requires the asset directory");
            } else if (argument.starts_with("--official-texture-rotation=") ||
                       argument.starts_with("--official-texture-tga=")) {
                rotateTexture = argument.starts_with("--official-texture-rotation=");
                officialTextureFolder = argument.substr(argument.find('=') + 1);
                Expect(!officialTextureFolder.empty(), "Missing r187 texture directory");
            } else if (argument == "--official-buffer-indexed" ||
                       argument == "--official-buffer-procedural" ||
                       argument == "--official-buffer-alpha" ||
                       argument == "--official-buffer-uint" ||
                       argument == "--official-buffer-points" ||
                       argument == "--official-buffer-interleaved") {
                officialBuffer = argument;
            } else if (argument.starts_with("--official-cube=")) {
                officialCubeTexture = argument.substr(std::string_view("--official-cube=").size());
                Expect(
                    !officialCubeTexture.empty(), "Official cube requires the path to crate.gif");
            } else if (argument == "--official-camera-array") {
                officialCameraArray = true;
            } else if (argument == "--official-morph-box") {
                officialMorph = XOS::Nerion::test::OfficialMorph::BOX;
            } else if (argument.starts_with("--official-morph-sphere=") ||
                       argument.starts_with("--official-morph-robot=") ||
                       argument.starts_with("--official-morph-face=")) {
                using XOS::Nerion::test::OfficialMorph;
                const auto split = argument.find('=');
                const auto mode  = argument.substr(0, split);
                officialMorph    = mode == "--official-morph-sphere" ? OfficialMorph::SPHERE
                                 : mode == "--official-morph-robot"  ? OfficialMorph::ROBOT
                                                                    : OfficialMorph::FACE;
                morphExamples    = argument.substr(split + 1);
                Expect(!morphExamples.empty(), "Official morph samples require the examples root");
            } else if (argument.starts_with("--official-helpers=")) {
                officialHelpers = argument.substr(std::string_view("--official-helpers=").size());
                Expect(!officialHelpers.empty(), "Official helpers require LeePerrySmith.glb");
            } else if (argument == "--official-rect-area") {
                officialRectArea = true;
            } else if (argument == "--official-transmission-profile") {
                officialTransmissionProfile = true;
            } else if (argument == "--object-outline") {
                objectOutlineCapture = true;
            } else if (
                argument.starts_with("--official-gltf-anisotropy=") ||
                argument.starts_with("--official-gltf-iridescence=")) {
                using Lamp           = XOS::Nerion::test::OfficialGltfLamp;
                officialGltfLamp     = argument.starts_with("--official-gltf-anisotropy=")
                                           ? Lamp::ANISOTROPY
                                           : Lamp::IRIDESCENCE;
                officialGltfExamples = argument.substr(argument.find('=') + 1);
                Expect(
                    !officialGltfExamples.empty(),
                    "Official GLB lamp requires the examples directory");
            } else if (argument == "--official-gltf-dispersion-profile") {
                officialGltfDispersionProfile = true;
            } else if (argument.starts_with("--official-gltf-dispersion=") ||
                       argument.starts_with("--official-gltf-sheen=")) {
                using Room           = XOS::Nerion::test::OfficialGltfRoom;
                officialGltfRoom     = argument.starts_with("--official-gltf-dispersion=")
                                           ? Room::DISPERSION
                                           : Room::SHEEN;
                officialGltfExamples = argument.substr(argument.find('=') + 1);
                Expect(!officialGltfExamples.empty(), "Official GLB requires the examples directory");
            } else if (argument == "--official-gltf-transmission-profile") {
                officialGltfTransmissionProfile = true;
            } else if (argument.starts_with("--official-gltf-transmission=")) {
                officialGltfTransmissionExamples = argument.substr(argument.find('=') + 1);
                Expect(
                    !officialGltfTransmissionExamples.empty(),
                    "Official glTF transmission requires the examples directory");
            } else if (argument.starts_with("--official-transmission=")) {
                officialTransmissionPanorama =
                    argument.substr(std::string_view{"--official-transmission="}.size());
                Expect(
                    !officialTransmissionPanorama.empty(),
                    "Official transmission requires royal_esplanade_2k.hdr.jpg");
            } else if (argument.starts_with("--official-instancing-dynamic=")) {
                officialDynamicTexture = argument.substr(
                    std::string_view{"--official-instancing-dynamic="}.size());
                Expect(!officialDynamicTexture.empty(), "Official dynamic grid requires edge3.jpg");
            } else if (argument == "--official-instancing-linear") {
                officialDynamicStandalone = false;
            } else if (argument == "--official-instancing-matrices") {
                officialDynamicFullMatrices = true;
            } else if (argument.starts_with("--official-instancing-performance=")) {
                officialInstancingAsset = argument.substr(
                    std::string_view{"--official-instancing-performance="}.size());
            } else if (argument.starts_with("--official-instancing-morph=")) {
                officialMorphAsset = argument.substr(
                    std::string_view{"--official-instancing-morph="}.size());
                Expect(!officialMorphAsset.empty(), "Official instanced morphs require Horse.glb");
            } else if (argument == "--official-morph-no-shadows") {
                officialMorphShadows = false;
            } else if (argument == "--official-morph-mixer") {
                officialMorphMixer = true;
            } else if (argument == "--official-morph-view") {
                officialMorphStandalone = false;
            } else if (argument == "--official-morph-no-camera-culling") {
                officialMorphCullCasters = false;
            } else if (argument.starts_with("--official-animation-multiple=")) {
                officialMultipleSoldiers = argument.substr(argument.find('=') + 1);
                Expect(!officialMultipleSoldiers.empty(), "Multiple soldiers require Soldier.glb");
            } else if (argument.starts_with("--official-soldier=")) {
                officialSoldierAsset =
                    argument.substr(std::string_view("--official-soldier=").size());
                Expect(
                    !officialSoldierAsset.empty(),
                    "Official Soldier requires a path to Soldier.glb");
            } else {
                handled = false;
            }
            if (handled) {
                continue;
            }
            handled = true;
            if (argument == "--three-reference") {
                referenceColorSpace = XOS::Nerion::TextureColorSpace::LINEAR;
            } else if (argument == "--three-reference-srgb") {
                referenceColorSpace = XOS::Nerion::TextureColorSpace::SRGB;
            } else if (argument == "--three-reference-lit") {
                litReference = true;
            } else if (argument == "--matcap" || argument == "--matcap-ortho") {
                matcapReference = argument == "--matcap-ortho";
            } else if (argument == "--toon") {
                toonReference = true;
            } else if (argument == "--three-reference-lambert") {
                lambertReference = true;
            } else if (argument == "--three-reference-classic-environment") {
                classicEnvironment = true;
            } else if (argument == "--three-reference-basic-environment") {
                basicEnvironment = true;
            } else if (argument == "--three-reference-hemisphere") {
                hemisphereLighting = true;
            } else if (argument == "--three-reference-light-probe") {
                lightProbe = true;
            } else if (
                argument == "--three-reference-fog-linear" ||
                argument == "--three-reference-fog-exp2") {
                fogReference = argument == "--three-reference-fog-exp2";
            } else if (argument == "--three-reference-punctual-decay") {
                punctualDecay = true;
            } else if (argument == "--rect-area-light") {
                rectAreaLight = true;
            } else if (argument == "--cube-camera" || argument == "--cube-camera-updated") {
                cubeCapture = argument == "--cube-camera" ? 0 : 1;
            } else if (
                argument == "--cube-environment" || argument == "--cube-environment-updated") {
                cubeEnvironment = argument == "--cube-environment" ? 0 : 1;
            } else if (argument == "--cube-environment-bench") {
                cubeEnvironmentBenchmark = true;
            } else if (argument == "--cube-environment-large") {
                cubeEnvironmentLarge = true;
            } else if (argument == "--cube-views") {
                cubeViews = true;
            } else if (argument == "--environment-box") {
                environmentBox = true;
            } else if (argument == "--temporal-gi") {
                indirectHistory = true;
            } else if (argument == "--deformed-world-visibility") {
                deformedWorldVisibility = true;
            } else if (argument == "--dense-world-visibility" ||
                       argument == "--dense-world-visibility-bench") {
                denseWorldVisibility = true;
                denseWorldTiming     = argument == "--dense-world-visibility-bench";
            } else if (
                argument == "--world-diffuse-bounces" ||
                argument == "--world-diffuse-bounces-bench") {
                worldDiffuseBounces = true;
                worldDiffuseTiming  = argument == "--world-diffuse-bounces-bench";
            } else if (argument == "--world-diffuse-relay-detail") {
                diffuseRelayDetail = true;
            } else if (argument == "--temporal-ssr") {
                reflectionHistory = true;
            } else if (argument == "--world-reflections") {
                worldReflections = true;
            } else if (argument == "--lit-world-reflections") {
                litWorldReflections = true;
            } else if (argument == "--asset-lifetimes") {
                assetLifetimes = true;
            } else if (argument == "--clearcoat" || argument == "--clearcoat-ibl") {
                clearcoatReference = argument == "--clearcoat-ibl";
            } else if (argument == "--anisotropy" || argument == "--anisotropy-ibl") {
                anisotropyReference = argument == "--anisotropy-ibl";
            } else if (argument == "--iridescence" || argument == "--iridescence-ibl") {
                iridescenceReference = argument == "--iridescence-ibl";
            } else if (argument == "--sheen" || argument == "--sheen-ibl") {
                sheenReference = argument == "--sheen-ibl";
            } else if (argument == "--rough-diffuse" || argument == "--rough-diffuse-ibl") {
                roughDiffuseReference = argument == "--rough-diffuse-ibl";
            } else if (argument == "--rough-diffuse-glb") {
                roughDiffuseGlb = true;
            } else if (argument == "--dispersion" || argument == "--dispersion-off") {
                dispersionReference = argument == "--dispersion-off";
            } else if (argument == "--unlit-alpha") {
                unlitAlphaReference = true;
            } else if (argument == "--vertex-colors" || argument == "--vertex-colors-animated") {
                vertexColorReference = argument == "--vertex-colors-animated" ? 1 : 0;
            } else if (argument == "--gltf-points" || argument == "--gltf-points-animated") {
                gltfPointCapture = argument == "--gltf-points-animated" ? 1 : 0;
            } else if (argument == "--point-glb") {
                gltfPointFile = "gltf-points.glb";
                pointMorphGlb = true;
            } else if (argument == "--gltf-point-morph") {
                gltfPointMorphCapture = 0;
            } else if (argument == "--gltf-point-morph-unit") {
                gltfPointMorphCapture = 1;
            } else if (argument == "--gltf-point-morph-sprites") {
                gltfPointMorphCapture = 2;
            } else if (argument == "--gltf-triangle-modes") {
                gltfTriangleModesCapture = 0;
            } else if (argument == "--gltf-triangle-modes-animated") {
                gltfTriangleModesCapture = 1;
            } else if (argument == "--gltf-triangle-modes-back") {
                gltfTriangleModesCapture = 2;
            } else if (argument == "--triangle-modes-glb") {
                triangleModesGlb = true;
            } else if (argument == "--gltf-lines" || argument == "--gltf-lines-animated") {
                gltfLineCapture = argument == "--gltf-lines-animated" ? 1 : 0;
            } else if (argument == "--gltf-punctual" || argument == "--gltf-punctual-animated") {
                gltfPunctualCapture = argument == "--gltf-punctual-animated" ? 1 : 0;
            } else if (argument == "--punctual-glb") {
                gltfPunctualGlb = true;
            } else if (argument == "--gltf-camera") {
                gltfCameraCapture = 0;
            } else if (argument == "--gltf-camera-animated") {
                gltfCameraCapture = 1;
            } else if (argument == "--gltf-camera-ortho") {
                gltfCameraCapture = 2;
            } else if (argument == "--gltf-camera-open") {
                gltfCameraCapture = 3;
            } else if (argument == "--camera-glb") {
                gltfCameraGlb = true;
            } else if (argument == "--meshopt" || argument == "--meshopt-animated") {
                meshoptCapture = argument == "--meshopt" ? 0 : 1;
            } else if (argument == "--meshopt-ext") {
                meshoptFixture = "meshopt-ext.gltf";
            } else if (argument == "--draco" || argument == "--draco-animated") {
                dracoCapture = argument == "--draco" ? 0 : 1;
            } else if (argument == "--draco-gltf") {
                dracoFixture = "gltf-draco.gltf";
            } else if (argument == "--basis-textures") {
                basisCapture = true;
            } else if (argument == "--webp-textures") {
                webpFixture = "gltf-webp.gltf";
            } else if (argument == "--webp-glb") {
                webpFixture = "gltf-webp.glb";
            } else if (argument.starts_with("--webp-bath=")) {
                webpBath = argument.substr(std::string_view{"--webp-bath="}.size());
            } else if (argument.starts_with("--avif-forest=")) {
                avifForest = argument.substr(std::string_view{"--avif-forest="}.size());
            } else if (argument.starts_with("--normal-tangent=")) {
                normalTangent = argument.substr(std::string_view{"--normal-tangent="}.size());
            } else if (argument == "--normal-tangent-back") {
                normalTangentBack = true;
            } else if (argument == "--normal-tangent-ibl") {
                normalTangentIbl = true;
            } else if (argument == "--gltf-instancing" || argument == "--gltf-instancing-edited") {
                instancingCapture = argument == "--gltf-instancing" ? 0 : 1;
            } else if (argument.starts_with("--gltf-variants=")) {
                constexpr std::array<std::string_view, 4> choices{"base", "glaze", "ink", "archive"};
                const auto choice = argument.substr(std::string_view{"--gltf-variants="}.size());
                const auto selected = std::ranges::find(choices, choice);
                Expect(selected != choices.end(), "Unknown glTF variant capture label");
                materialVariantCapture = static_cast<unsigned>(selected - choices.begin());
            } else if (
                argument.starts_with("--animation-blend=") ||
                argument.starts_with("--animation-additive=")) {
                constexpr std::array<std::string_view, 4> normal{"single", "weighted", "fade", "end"};
                constexpr std::array<std::string_view, 4> additive{"weighted", "extrapolated", "solo", "rest"};
                animationAdditiveCapture = argument.starts_with("--animation-additive=");
                const auto& choices = animationAdditiveCapture ? additive : normal;
                const auto choice = argument.substr(argument.find('=') + 1);
                const auto selected = std::ranges::find(choices, choice);
                Expect(selected != choices.end(), "Unknown animation blend capture label");
                animationBlendCapture = static_cast<unsigned>(selected - choices.begin());
            } else {
                handled = false;
            }
            if (handled) {
                continue;
            }
            handled = true;
            if (argument == "--instancing-glb") {
                instancingGlb = true;
            } else if (argument == "--mesh-instancing-bench") {
                meshInstanceBench = true;
            } else if (argument == "--pbr-pipeline-reuse") {
                pbrPipelineReuse = true;
            } else if (argument == "--lines-glb") {
                linesGlb = true;
            } else if (argument == "--wide-lines") {
                wideLinesCapture = true;
            } else if (argument == "--gaussian-splats") {
                gaussianCapture = true;
            } else if (argument.starts_with("--gaussian-reference=")) {
                gaussianReference = argument.substr(std::string_view{"--gaussian-reference="}.size());
            } else if (argument == "--gaussian-hdr") {
                gaussianHdr = true;
            } else if (
                argument.starts_with("--gaussian-orbit-bench=") ||
                argument.starts_with("--gaussian-orbit-gpu-bench=")) {
                gaussianOrbitBench = argument.substr(argument.find('=') + 1);
                gaussianOrbitCompletion = argument.starts_with("--gaussian-orbit-gpu-bench=");
            } else if (argument == "--wide-lines-bench") {
                wideLineBench = 32768;
            } else if (argument == "--wide-lines-bench=1000000") {
                wideLineBench = 1000000;
            } else if (argument == "--wide-lines-cull-bench") {
                wideLineBench = 1000000;
                wideLineCullBench = true;
            } else if (
                argument == "--wide-lines-world-cull-bench" ||
                argument == "--wide-lines-world-cull-bench=64") {
                worldLineBands = argument.ends_with("=64") ? 64 : 16;
            } else if (
                argument == "--wide-lines-spatial" || argument == "--wide-lines-spatial-dashed") {
                wideLineSpatialCapture = argument == "--wide-lines-spatial-dashed";
            } else if (argument == "--wireframe") {
                wireframeCapture = true;
            } else if (argument == "--shadow-material") {
                shadowMaterialCapture = true;
            } else if (argument == "--depth-material") {
                depthMaterialCapture = true;
            } else if (argument == "--sprites") {
                spriteCapture = true;
            } else if (argument == "--render-order") {
                renderOrderCapture = true;
            } else if (argument == "--material-blending") {
                materialBlendingCapture = true;
            } else if (argument == "--depth-controls") {
                depthControlsCapture = true;
            } else if (argument == "--depth-functions") {
                depthFunctionsCapture = true;
            } else if (argument == "--color-write") {
                colorWriteCapture = true;
            } else if (argument == "--polygon-offset") {
                polygonOffsetCapture = true;
            } else if (argument == "--custom-blending") {
                customBlendingCapture = true;
            } else if (argument == "--transparent-faces") {
                transparentFacesCapture = true;
            } else if (argument == "--transmission-backfaces") {
                transmissionBackfacesCapture = true;
            } else if (argument == "--material-sides") {
                materialSidesCapture = true;
            } else if (argument == "--wide-lines-aa") {
                wideLineAntialiasCapture = true;
            } else if (argument == "--msaa") {
                msaaCapture = true;
            } else if (argument == "--hdr-msaa-coverage") {
                hdrMsaaCoverage = true;
            } else if (argument == "--ssaa") {
                ssaaCapture = true;
            } else if (argument == "--taa") {
                taaCapture = true;
            } else if (argument == "--gltf-uv" || argument == "--gltf-uv-faded") {
                uvReference = argument == "--gltf-uv-faded" ? 1 : 0;
            } else if (argument == "--khronos-uv") {
                khronosUv = true;
            } else if (argument == "--frosted-glass" || argument == "--frosted-glass-msaa") {
                frostedGlassSamples = argument == "--frosted-glass-msaa" ? 4 : 1;
            } else if (
                argument == "--frosted-glass-bench" || argument == "--frosted-glass-lit-bench") {
                glassBenchmark = argument == "--frosted-glass-lit-bench";
            } else if (argument == "--hdr-environment-atlas") {
                hdrAtlasCheck.emplace();
            } else if (argument.starts_with("--hdr-environment-atlas=")) {
                hdrAtlasCheck.emplace(argument.substr(std::string_view{"--hdr-environment-atlas="}.size()));
            } else if (argument.starts_with("--hdr-background=")) {
                hdrAtlasCheck.emplace(
                    argument.substr(std::string_view{"--hdr-background="}.size()));
                hdrBackground = true;
            } else if (argument == "--hdr-compact") {
                hdrResolution = XOS::Nerion::Environment::Resolution::COMPACT;
            } else if (argument.starts_with("--reflection-strength=")) {
                screenReflections = std::stof(std::string(argument.substr(22)));
            } else if (argument.starts_with("--screen-lighting=")) {
                screenLighting = argument.substr(18);
            } else if (argument.starts_with("--screen-lighting-history-frames=")) {
                constexpr std::string_view kPrefix{"--screen-lighting-history-frames="};
                const auto                 frames = argument.substr(kPrefix.size());
                const auto                 end    = frames.data() + frames.size();
                const auto parsed = std::from_chars(frames.data(), end, screenHistoryFrames);
                Expect(
                    parsed.ec == std::errc{} && parsed.ptr == end,
                    "Screen lighting history frames must be a nonnegative integer");
            } else if (argument == "--no-shadows") {
                screenShadows = false;
            } else if (argument == "--screen-lighting-fxaa") {
                screenFxaa = true;
            } else if (argument == "--fxaa") {
                fxaaCapture = true;
            } else if (argument == "--fxaa-view") {
                fxaaViewCapture = true;
            } else if (argument == "--smaa") {
                smaaCapture = true;
            } else if (argument == "--lut") {
                lutCapture = true;
            } else if (argument == "--texture-overlay") {
                textureOverlayCapture = true;
            } else if (argument == "--cube-texture") {
                cubeTextureCapture = true;
            } else if (argument == "--render-pixelated") {
                renderPixelatedCapture = true;
            } else if (argument == "--outline") {
                outlineCapture = true;
            } else if (argument == "--frustum-bench") {
                frustumBench = true;
            } else if (argument == "--gi-bench") {
                indirectBench = true;
            } else if (argument == "--gi-shadow-culling") {
                indirectShadowCulling = true;
            } else if (
                argument == "--gi-culling-bench" || argument == "--gi-culling-bench=emitters") {
                indirectCullingEmitters = argument.ends_with("=emitters");
            } else if (argument == "--halftone" || argument == "--halftone-flat") {
                halftoneCapture = argument == "--halftone-flat";
            } else if (argument == "--lod-layers") {
                lodCapture = true;
            } else if (argument == "--camera-view-offset") {
                cameraViewOffset = true;
            } else if (argument == "--camera-framing-check") {
                cameraFraming = true;
            } else if (argument == "--clipping-planes") {
                clippingPlanes = true;
            } else if (argument == "--material-clipping") {
                materialClipping = true;
            } else if (argument == "--alpha-to-coverage") {
                alphaToCoverage = true;
            } else if (argument == "--alpha-hash") {
                alphaHash = true;
            } else if (argument == "--normal-alpha-hash") {
                normalAlphaHash = true;
            } else if (argument == "--basic-maps") {
                basicMaps = true;
            } else if (argument == "--lit-surface-maps") {
                litSurfaceMaps = true;
            } else if (argument == "--scene-override") {
                sceneOverride = true;
            } else if (argument == "--material-groups") {
                materialGroups = true;
            } else if (argument == "--morph-colors") {
                morphColors = true;
            } else if (argument == "--instance-morphs") {
                instanceMorphs = true;
            } else if (argument == "--opaque-shadow-instances") {
                opaqueShadowInstances = true;
            } else if (argument == "--morph-culling-bench") {
                morphCullingBench = true;
            } else if (argument == "--dense-morph-bench") {
                denseMorphBench = true;
            } else if (argument == "--dense-morph-profile") {
                denseMorphProfile = true;
            } else if (argument == "--draw-range") {
                drawRange = true;
            } else if (argument == "--native-primitive-ranges") {
                nativePrimitiveRanges = true;
            } else if (argument == "--draw-range-bench") {
                drawRangeBench = true;
            } else if (argument == "--point-culling-bench") {
                pointCullingBench = true;
            } else if (argument == "--points") {
                pointCapture = true;
            } else if (argument == "--fxaa-input") {
                fxaaInput = true;
            } else if (argument == "--hdr-output") {
                hdrOutput = true;
            } else if (argument == "--tone-mapping") {
                toneMapping = true;
            } else if (argument == "--hdr-additive-output") {
                hdrAdditiveOutput = true;
            } else if (argument == "--afterimage" || argument == "--afterimage-view") {
                afterimageCapture = argument == "--afterimage-view";
            } else if (argument == "--glitch") {
                glitchCapture = true;
            } else if (argument == "--transition") {
                transitionCapture = true;
            } else if (argument == "--mask" || argument == "--mask-triangles") {
                maskPrimitivesCapture = argument == "--mask";
            } else if (argument == "--save-pass") {
                saveCapture = true;
            } else if (argument == "--ssao") {
                ssaoCapture = true;
            } else if (argument == "--sao") {
                saoCapture = true;
            } else if (argument == "--batch-guide") {
                batchGuideCapture = true;
            } else {
                handled = false;
            }
            if (handled) {
                continue;
            }
            if (argument == "--scene-helpers") {
                sceneHelpersCapture = true;
            } else if (argument == "--gtao") {
                gtaoCapture = true;
            } else if (argument == "--ssr") {
                ssrCapture = true;
            } else if (argument == "--planar-reflection") {
                planarCapture = true;
            } else if (argument == "--depth-mirror") {
                depthMirrorCapture = true;
            } else if (argument == "--shader-pass") {
                customShaderCapture = true;
            } else if (argument == "--bokeh" || argument == "--bokeh-ortho") {
                bokehCapture = argument == "--bokeh-ortho";
            } else if (argument == "--unreal-bloom" || argument == "--unreal-bloom-wide") {
                unrealBloomCapture = argument == "--unreal-bloom-wide";
            } else if (argument.starts_with("--fbx=")) {
                fbx = argument.substr(6);
            } else if (argument.starts_with("--fbx-morph=")) {
                fbxMorph = argument.substr(12);
            } else if (argument.starts_with("--fbx-animation=")) {
                fbxAnimation = argument.substr(16);
            } else if (argument.starts_with("--obj=")) {
                obj = argument.substr(6);
            } else if (argument.starts_with("--michelle=")) {
                michelle = argument.substr(11);
            } else if (argument.starts_with("--unlit-model=")) {
                unlitModel = argument.substr(14);
            } else if (argument.starts_with("--samba-skia=")) {
                sambaShowcase = argument.substr(13);
            } else if (argument.starts_with("--robot=")) {
                robot = argument.substr(8);
            } else if (argument.starts_with("--skin-state=")) {
                skinState = argument.substr(13);
            } else if (argument == "--morph-demo") {
                morphDemo = std::filesystem::path{NXR_DESKTOP_ASSETS} / "RobotExpressive.glb";
            } else if (argument == "--facecap-demo") {
                morphDemo = XOS::Nerion::sample::MorphShowcase::FaceCapPath(NXR_DESKTOP_ASSETS);
            } else if (argument.starts_with("--morph-demo=")) {
                morphDemo = argument.substr(13);
            } else if (argument.starts_with("--morph=")) {
                morph = argument.substr(8);
            } else if (argument.starts_with("--dragon-gallery=")) {
                dragonGallery = argument.substr(std::string_view{"--dragon-gallery="}.size());
            } else if (argument.starts_with("--dragon=")) {
                dragon = argument.substr(9);
            } else if (argument.starts_with("--dragon-stress=")) {
                dragon       = argument.substr(16);
                dragonStress = true;
            } else if (argument == "--dragon-repeat-check") {
                dragonRepeat = true;
            } else if (argument == "--opaque") {
                glass = false;
            } else if (argument.starts_with("--pose=")) {
                pose = std::stof(std::string{argument.substr(7)});
            } else if (argument == "--ibl") {
                ibl = true;
            } else {
                throw std::invalid_argument("Unknown test option");
            }
        }
        Expect(!dragonRepeat || !dragon.empty(), "--dragon-repeat-check requires --dragon=FILE");
        TestSceneOwnership();
        TestTextureDecoding();
        TestGltfLoading();
        TestFbxLoading();
        TestFbxBlendShapeImport();
        TestFbxAnimationImport();
        TestGltfSpecular();
        TestMorphAnimation();
        XOS::Nerion::test::VerifyEmissiveVolumes();
        // Device shared by the headless image tests.
        TestAfterimagePlanning();
        TestGlitchPlanning();
        TestSavePlanning();
        if (denseMorphProfile) {
            const auto captured = XOS::Nerion::test::ProfileDenseMorphs(options);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (worldLineBands) {
            const auto image = XOS::Nerion::test::BenchmarkWorldLines(options, worldLineBands);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (glassBenchmark) {
            const auto uniform =
                XOS::Nerion::test::BenchmarkGlass(options, *glassBenchmark, !output.empty());
            if (!output.empty()) {
                WritePpm(uniform, output);
            }
            return 0;
        }
        if (hdrAtlasCheck) {
            XOS::Nerion::Isolated renderer(options);
            // Verify RGBM range and directional seams alongside the floating-point atlas.
            TestEnvironment(renderer);
            TestDirectionalEnvironment(renderer);
            const auto image =
                VerifyHdrEnvironmentAtlas(renderer, options, *hdrAtlasCheck, hdrResolution, hdrBackground);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (!officialMorphAsset.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialInstancingMorph(
                    options, officialMorphAsset, officialMorphShadows, officialMorphMixer,
                    officialMorphStandalone, officialMorphCullCasters);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialInstancingMorph(
                             renderer, officialMorphAsset, officialMorphShadows, officialMorphMixer,
                             officialMorphStandalone, officialMorphCullCasters),
                         output);
            }
            return 0;
        }
        if (!officialDynamicTexture.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialInstancingDynamic(
                    options, officialDynamicTexture, officialDynamicStandalone,
                    officialDynamicFullMatrices);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialInstancingDynamic(
                             renderer, officialDynamicTexture, officialDynamicStandalone,
                             officialDynamicFullMatrices), output);
            }
            return 0;
        }
        if (!officialForestAsset.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialForest(options, officialForestAsset);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialForest(renderer, officialForestAsset), output);
            }
            return 0;
        }
        if (officialAfterimage) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialAfterimage(options);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialAfterimage(renderer), output);
            }
            return 0;
        }
        if (!officialObjAsset.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialObj(options, officialObjAsset);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialObj(renderer, officialObjAsset), output);
            }
            return 0;
        }
        if (!officialHorseAsset.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialHorse(options, officialHorseAsset);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialHorse(renderer, officialHorseAsset), output);
            }
            return 0;
        }
        if (!officialHelmetAssets.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialGltfInstancing(options, officialHelmetAssets);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialGltfInstancing(renderer, officialHelmetAssets),
                         output);
            }
            return 0;
        }
        if (!officialBuffer.empty() || !officialTextureFolder.empty()) {
            using namespace XOS::Nerion::test;
            /*
             * Both capture and timing present a single canvas with no retained
             * compositing step, matching the original WebGL drawing buffer.
             */
            constexpr XOS::Nerion::OutputTransform display{
                .srgb_ = true, .srgb_before_resolve_ = true};
            const auto run = [&](const auto& view, const auto& pose) {
                if (output.empty()) {
                    BenchmarkOfficialFrames(
                        options, view, pose, display, [](auto&, auto&) {}, true);
                } else {
                    XOS::Nerion::Isolated renderer(options);
                    WritePpm(CaptureOfficialFrames(
                        renderer, view, pose, kOfficialCaptureFrames, display, true), output);
                }
            };
            if (!officialTextureFolder.empty()) {
                WithTextureScene(officialTextureFolder, rotateTexture, run);
            } else {
                WithBufferGeometry(officialBuffer, run);
            }
            return 0;
        }
        if (!officialCubeTexture.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialCube(options, officialCubeTexture);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(
                    XOS::Nerion::test::CaptureOfficialCube(renderer, officialCubeTexture), output);
            }
            return 0;
        }
        if (officialMorph) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialMorph(options, *officialMorph, morphExamples);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialMorph(
                             renderer, *officialMorph, morphExamples),
                         output);
            }
            return 0;
        }
        if (officialCameraArray) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialCameraArray(options);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialCameraArray(renderer), output);
            }
            return 0;
        }
        if (!officialHelpers.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialHelpers(options, officialHelpers);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialHelpers(renderer, officialHelpers), output);
            }
            return 0;
        }
        if (officialRectArea) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialRectArea(options);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialRectArea(renderer), output);
            }
            return 0;
        }
        if (objectOutlineCapture) {
            XOS::Nerion::Isolated renderer(options);
            const auto image = XOS::Nerion::test::VerifyObjectOutlines(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            std::cout << "Sobel outlines, widths, alpha and mask reuse passed\n";
            return 0;
        }
        if (officialGltfLamp) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialGltfLamp(
                    options, *officialGltfLamp, officialGltfExamples);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(
                    XOS::Nerion::test::CaptureOfficialGltfLamp(
                        renderer, *officialGltfLamp, officialGltfExamples),
                    output);
            }
            return 0;
        }
        if (officialGltfDispersionProfile) {
            Expect(officialGltfRoom == XOS::Nerion::test::OfficialGltfRoom::DISPERSION &&
                   output.empty(), "Dispersion profiling requires a stock examples directory");
            XOS::Nerion::test::ProfileOfficialGltfDispersion(options, officialGltfExamples);
            return 0;
        }
        if (officialGltfRoom) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialGltfRoom(
                    options, *officialGltfRoom, officialGltfExamples);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(
                    XOS::Nerion::test::CaptureOfficialGltfRoom(
                        renderer, *officialGltfRoom, officialGltfExamples),
                    output);
            }
            return 0;
        }
        if (!officialInstancingAsset.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialInstancingPerformance(options, officialInstancingAsset);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialInstancingPerformance(
                             renderer, officialInstancingAsset), output);
            }
            return 0;
        }
        if (officialGltfTransmissionProfile) {
            Expect(
                output.empty() && !officialGltfTransmissionExamples.empty(),
                "glTF transmission profiling requires the examples directory and no output image");
            XOS::Nerion::test::ProfileOfficialGltfTransmission(
                options, officialGltfTransmissionExamples);
            return 0;
        }
        if (!officialGltfTransmissionExamples.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialGltfTransmission(
                    options, officialGltfTransmissionExamples);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(
                    XOS::Nerion::test::CaptureOfficialGltfTransmission(
                        renderer, officialGltfTransmissionExamples),
                    output);
            }
            return 0;
        }
        if (officialTransmissionProfile) {
            Expect(
                output.empty() && !officialTransmissionPanorama.empty(),
                "Transmission profiling requires --official-transmission=ASSET without --output");
            XOS::Nerion::test::ProfileOfficialTransmission(options, officialTransmissionPanorama);
            return 0;
        }
        if (!officialTransmissionPanorama.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialTransmission(options, officialTransmissionPanorama);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(XOS::Nerion::test::CaptureOfficialTransmission(
                             renderer, officialTransmissionPanorama), output);
            }
            return 0;
        }
        if (!officialMultipleSoldiers.empty()) {
            if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialMultipleSoldiers(options, officialMultipleSoldiers);
            } else {
                XOS::Nerion::Isolated renderer(options);
                const auto image =
                    XOS::Nerion::test::CaptureOfficialMultipleSoldiers(renderer, officialMultipleSoldiers);
                WritePpm(image, output);
            }
            return 0;
        }
        if (!officialSoldierAsset.empty()) {
            if (!skinState.empty()) {
                Expect(
                    output.empty(), "Soldier skin snapshots use --skin-state=DIR without --output");
                XOS::Nerion::test::WriteOfficialSoldierSkinStates(officialSoldierAsset, skinState);
            } else if (output.empty()) {
                XOS::Nerion::test::BenchmarkOfficialSoldier(options, officialSoldierAsset);
            } else {
                XOS::Nerion::Isolated renderer(options);
                WritePpm(
                    XOS::Nerion::test::CaptureOfficialSoldier(renderer, officialSoldierAsset),
                    output);
            }
            return 0;
        }
        if (!cubeAoRoom.empty()) {
            using namespace XOS::Nerion;
            Scene scene;
            scene.background_ = Color{0, 0, 0, 1};
            const auto asset = ModelLoader{}.Load(cubeAoRoom);
            Expect(asset.cameras_.size() == 1 && asset.scene_, "Missing cube AO camera or geometry");
            scene.Add(asset.scene_);
            scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 3.0f));
            scene.SetHighQualityRendering();
            scene.SetScreenSpaceReflections(std::nullopt);
            scene.SetScreenSpaceIndirectLight(std::nullopt);
            scene.shadows_enabled_ = false;
            if (cubeAoOpen) {
                scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
            }
            // Dividing by the open render cancels the angular material response in linear space.
            const SceneView view{scene, *asset.cameras_.front()};
            constexpr PixelSize kSize{640, 400};
            constexpr OutputTransform kLinear{.linear_hdr_ = true};
            if (output.empty()) {
                test::BenchmarkOfficialFrames(options, view, [](unsigned) {}, kLinear,
                    [](Detail::Device&, Detail::Compositor&) {}, false, kSize);
            } else {
                Isolated renderer{options};
                renderer.SetOutputTransform(kLinear);
                WritePpm(renderer.RenderToImage(view, kSize), output);
            }
            return 0;
        }
        if (!lightingCases.empty()) {
            using namespace XOS::Nerion;
            Expect(!output.empty(), "A lighting sweep requires an output directory");
            std::filesystem::create_directories(output);
            const auto suffix = options.backend_ == Backend::METAL ? "-metal.ppm" :
                                options.backend_ == Backend::GLES ? "-gles.ppm" :
                                options.backend_ == Backend::VULKAN ? "-vulkan.ppm" :
                                options.backend_ == Backend::D3D12 ? "-d3d12.ppm" : nullptr;
            Expect(suffix != nullptr, "Specify an explicit lighting backend");
            constexpr PixelSize size{640, 400};
            Isolated renderer{options};
            renderer.SetOutputTransform({ToneMapping::ACES_FILMIC, 1, true});
            /*
             * Keep the device and compiled pipelines warm across all scenes.
             * Fresh Views isolate temporal state and each pair shares its HDR bake.
             */
            for (const auto& [path, hdr] : lightingCases) {
                auto panorama = path;
                const auto environment = hdr ? Environment::LoadHdr(panorama.replace_extension(".hdr"))
                                             : nullptr;
                for (const bool high : {true, false}) {
                    /*
                     * Keep progressive captures separate so a still cannot
                     * overwrite a realtime result with different sampling.
                     */
                    if (materialLightTaa && !high) {
                        continue;
                    }
                    Scene scene;
                    const auto camera = test::LoadMaterialLightRoom(scene, path, screenShadows, high);
                    scene.environment_ = environment;
                    if (materialLightTaa) {
                        scene.SetTaa(TaaOptions{});
                    }
                    const SceneView view{scene, *camera};
                    /*
                     * Use the same warmup schedule as a standalone capture.
                     * A single readback follows the final accumulated sample.
                     */
                    const unsigned warmup = materialLightTaa ? 31 : 12;
                    for (unsigned frame = 0; frame < warmup; ++frame) {
                        renderer.UpdateView(view, size);
                    }
                    const auto mode = materialLightTaa ? "-taa" : (high ? "-high" : "-normal");
                    const auto file = path.stem().string() + mode + suffix;
                    WritePpm(renderer.RenderToImage(view, size), output / file);
                    std::cout << file << std::endl;
                }
            }
            return 0;
        }
        if (!materialLightRoom.empty()) {
            using namespace XOS::Nerion;
            Scene scene;
            const auto camera = test::LoadMaterialLightRoom(
                scene, materialLightRoom, screenShadows, materialLightHigh);
            /*
             * Use the same RGBE data and radiometric strength in both quality modes.
             */
            if (materialLightTaa) {
                scene.SetTaa(TaaOptions{});
            }
            if (!materialLightIbl.empty()) {
                scene.environment_ = Environment::LoadHdr(materialLightIbl);
                scene.environment_intensity_ = 1;
            }
            const SceneView           view{scene, *camera};
            constexpr PixelSize       kSize{640, 400};
            constexpr OutputTransform kDisplay{ToneMapping::ACES_FILMIC, 1, true};
            if (output.empty()) {
                // Timings use the same raster and camera, with readback outside both sequences.
                test::BenchmarkOfficialFrames(options, view, [](unsigned) {}, kDisplay,
                    [](Detail::Device&, Detail::Compositor&) {}, false, kSize);
            } else {
                Isolated renderer{options};
                renderer.SetOutputTransform(kDisplay);
                /*
                 * A still should consume the complete progressive sequence.
                 * RenderToImage supplies its final sample after 31 updates.
                 */
                const unsigned warmup = materialLightTaa ? 31 : 12;
                for (unsigned frame = 0; frame < warmup; ++frame) {
                    renderer.UpdateView(view, kSize);
                }
                WritePpm(renderer.RenderToImage(view, kSize), output);
            }
            return 0;
        }
        XOS::Nerion::Isolated renderer(options);
        if (skiaViews) {
#if defined(NXR_HAS_SKIA)
            Expect(renderer.SupportsSkia(), "The selected backend must support GPU Skia Views");
            const bool direct3D = renderer.GetBackend() == XOS::Nerion::Backend::D3D12;
            if (direct3D) {
                /*
                 * Keep the lit material table resident while Ganesh submits on the same queue.
                 * The next environment capture must sample a fresh set of core textures.
                 */
                static_cast<void>(XOS::Nerion::test::CaptureRectAreaLights(renderer));
            }
            const auto comparison = TestSkiaViews(renderer);
            TestRetainedViews(renderer);
            TestHdrSkia(renderer);
            if (direct3D) {
                static_cast<void>(XOS::Nerion::test::CaptureCubeEnvironment(renderer));
            }
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
#else
            throw std::logic_error("--skia-views requires a Skia-enabled build");
#endif
        }
        if (highQualityCheck) {
            TestHighQualityRendering(renderer);
            TestOffscreenEmission(renderer);
            return 0;
        }
        if (cameraFraming) {
            TestCameraFraming(renderer, output);
            return 0;
        }
        if (assetLifetimes) {
            XOS::Nerion::test::TestAssetLifetimes(renderer, NXR_TEXTURE_FIXTURES);
            return 0;
        }
        if (planarCapture) {
            Expect(!output.empty(), "Planar reflection capture requires --output=FILE");
            WritePpm(CapturePlanarReflection(renderer), output);
            return 0;
        }
        if (depthMirrorCapture) {
            Expect(!output.empty(), "Depth mirror capture requires --output=FILE");
            WritePpm(CaptureDepthMirror(renderer), output);
            return 0;
        }
        if (customShaderCapture) {
            Expect(!output.empty(), "Shader pass capture requires --output=FILE");
            WritePpm(CaptureShaderPass(renderer), output);
            return 0;
        }
        if (ssrCapture) {
            Expect(!output.empty(), "SSR reference capture requires --output=FILE");
            WritePpm(CaptureSsr(renderer), output);
            return 0;
        }
        if (sceneHelpersCapture) {
            Expect(!output.empty(), "Scene helper capture requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureSceneHelpers(renderer), output);
            return 0;
        }
        if (batchGuideCapture) {
            Expect(!output.empty(), "Batch and GTAO capture requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureBatchGuide(renderer), output);
            return 0;
        }
        if (gtaoCapture) {
            Expect(!output.empty(), "GTAO reference capture requires --output=FILE");
            WritePpm(CaptureGtao(renderer), output);
            return 0;
        }
        if (saoCapture) {
            Expect(!output.empty(), "SAO reference capture requires --output=FILE");
            WritePpm(CaptureSao(renderer), output);
            return 0;
        }
        if (ssaoCapture) {
            Expect(!output.empty(), "SSAO reference capture requires --output=FILE");
            WritePpm(CaptureSsao(renderer), output);
            return 0;
        }
        if (saveCapture) {
            Expect(!output.empty(), "SavePass reference capture requires --output=FILE");
            TestSavePass(renderer);
            WritePpm(CaptureSavePass(renderer), output);
            return 0;
        }
        if (maskPrimitivesCapture) {
            Expect(!output.empty(), "Mask reference capture requires --output=FILE");
            WritePpm(TestPostMask(renderer, *maskPrimitivesCapture), output);
            return 0;
        }
        if (transitionCapture) {
            Expect(!output.empty(), "Transition reference capture requires --output=FILE");
            TestTransition(renderer);
            WritePpm(CaptureTransition(renderer), output);
            return 0;
        }
        if (glitchCapture) {
            Expect(!output.empty(), "Glitch reference capture requires --output=FILE");
            WritePpm(CaptureGlitch(renderer), output);
            return 0;
        }
        if (afterimageCapture) {
            Expect(!output.empty(), "Afterimage reference capture requires --output=FILE");
            WritePpm(CaptureAfterimage(renderer, *afterimageCapture), output);
            return 0;
        }
        if (bokehCapture) {
            Expect(!output.empty(), "Bokeh reference capture requires --output=FILE");
            WritePpm(TestBokeh(renderer, *bokehCapture), output);
            return 0;
        }
        if (unrealBloomCapture) {
            Expect(!output.empty(), "Unreal Bloom reference capture requires --output=FILE");
            WritePpm(TestUnrealBloom(renderer, *unrealBloomCapture), output);
            return 0;
        }
        if (smaaCapture) {
            Expect(!output.empty(), "SMAA reference capture requires --output=FILE");
            WritePpm(TestSmaa(renderer), output);
            return 0;
        }
        if (lutCapture) {
            Expect(!output.empty(), "LUT reference capture requires --output=FILE");
            WritePpm(TestColorLut(renderer), output);
            return 0;
        }
        if (textureOverlayCapture) {
            Expect(!output.empty(), "Texture overlay reference capture requires --output=FILE");
            WritePpm(TestTextureOverlay(renderer), output);
            return 0;
        }
        if (cubeTextureCapture) {
            Expect(!output.empty(), "Cube texture reference capture requires --output=FILE");
            WritePpm(TestCubeTexturePass(renderer), output);
            return 0;
        }
        if (renderPixelatedCapture) {
            Expect(!output.empty(), "RenderPixelated reference capture requires --output=FILE");
            WritePpm(TestRenderPixelated(renderer), output);
            return 0;
        }
        if (outlineCapture) {
            Expect(!output.empty(), "Outline reference capture requires --output=FILE");
            WritePpm(TestOutline(renderer), output);
            return 0;
        }
        if (frustumBench) {
            BenchmarkFrustum(renderer);
            return 0;
        }
        if (indirectShadowCulling) {
            const auto capture = XOS::Nerion::test::CaptureIndirectCameraCulling(options);
            if (!output.empty()) {
                WritePpm(capture, output);
            }
            return 0;
        }
        if (indirectBench || indirectCullingEmitters) {
            const auto benchmark = indirectCullingEmitters
                ? XOS::Nerion::test::BenchmarkIndirectCulling(options, *indirectCullingEmitters)
                : BenchmarkIndirect(renderer);
            if (!output.empty()) {
                WritePpm(benchmark, output);
            }
            return 0;
        }
        if (halftoneCapture) {
            Expect(!output.empty(), "Halftone reference capture requires --output=FILE");
            WritePpm(TestHalftone(renderer, *halftoneCapture), output);
            return 0;
        }
        if (lodCapture) {
            Expect(!output.empty(), "LOD and layers reference capture requires --output=FILE");
            WritePpm(TestLodLayers(renderer), output);
            return 0;
        }
        if (cameraViewOffset) {
            Expect(!output.empty(), "Camera view offset capture requires --output=FILE");
            WritePpm(TestCameraViewOffset(renderer), output);
            return 0;
        }
        if (clippingPlanes) {
            const auto captured = TestSceneClipping(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (materialClipping) {
            const auto captured = TestMaterialClipping(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            TestMaterialShadowClipping(renderer);
            return 0;
        }
        if (pointCullingBench) {
            const auto captured = XOS::Nerion::test::BenchmarkPointCulling(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (drawRangeBench) {
            XOS::Nerion::test::BenchmarkDrawRange(renderer);
            return 0;
        }
        if (nativePrimitiveRanges) {
            XOS::Nerion::test::VerifyNativePrimitiveRanges(renderer);
            return 0;
        }
        if (drawRange) {
            const auto captured = XOS::Nerion::test::VerifyDrawRanges(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (alphaHash || normalAlphaHash) {
            const auto captured = TestAlphaHash(renderer, normalAlphaHash);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (basicMaps) {
            const auto captured = TestBasicMaps(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            TestMaterialShadowClipping(renderer);
            return 0;
        }
        if (litSurfaceMaps) {
            const auto captured = TestLitSurfaceMaps(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            renderer.SetTransparentBackground(false);
            TestTransmission(renderer);
            TestShadowMaps(renderer);
            return 0;
        }
        if (sceneOverride) {
            const auto captured = TestSceneMaterialOverride(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (materialGroups) {
            const auto captured = TestMaterialGroups(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (morphColors) {
            const auto captured = TestMorphColors(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (instanceMorphs) {
            const auto captured = TestInstanceMorphs(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (opaqueShadowInstances) {
            const auto captured = TestOpaqueShadowInstances(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (morphCullingBench) {
            const auto captured = XOS::Nerion::test::BenchmarkMorphCulling(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (denseMorphBench) {
            const auto captured = XOS::Nerion::test::BenchmarkDenseMorphs(renderer);
            if (!output.empty()) {
                WritePpm(captured, output);
            }
            return 0;
        }
        if (alphaToCoverage) {
            static_cast<void>(TestAlphaToCoverage(renderer, output));
            return 0;
        }
        if (pointCapture) {
            Expect(!output.empty(), "Point reference capture requires --output=FILE");
            WritePpm(TestPoints(renderer), output);
            return 0;
        }
        if (gltfPointCapture) {
            Expect(!output.empty(), "glTF point reference capture requires --output=FILE");
            WritePpm(TestGltfPoints(renderer, gltfPointFile)[*gltfPointCapture], output);
            return 0;
        }
        if (gltfPointMorphCapture) {
            Expect(!output.empty(), "glTF point morph reference capture requires --output=FILE");
            WritePpm(TestGltfPointMorph(renderer, pointMorphGlb)[*gltfPointMorphCapture], output);
            return 0;
        }
        if (gltfTriangleModesCapture) {
            Expect(!output.empty(), "glTF topology reference capture requires --output=FILE");
            WritePpm(
                TestGltfTriangleModes(renderer, triangleModesGlb)[*gltfTriangleModesCapture],
                output);
            return 0;
        }
        if (gltfLineCapture) {
            Expect(!output.empty(), "glTF line reference capture requires --output=FILE");
            WritePpm(TestGltfLines(renderer, linesGlb)[*gltfLineCapture], output);
            return 0;
        }
        if (gltfPunctualCapture) {
            Expect(!output.empty(), "glTF punctual lights capture requires --output=FILE");
            WritePpm(TestGltfPunctualLights(renderer, gltfPunctualGlb)[*gltfPunctualCapture], output);
            return 0;
        }
        if (gltfCameraCapture) {
            Expect(!output.empty(), "glTF camera reference capture requires --output=FILE");
            WritePpm(TestGltfCameras(renderer, gltfCameraGlb)[*gltfCameraCapture], output);
            return 0;
        }
        if (meshoptCapture) {
            Expect(!output.empty(), "Meshopt capture requires --output=FILE");
            WritePpm(CaptureMeshopt(renderer, meshoptFixture)[*meshoptCapture], output);
            return 0;
        }
        if (dracoCapture) {
            Expect(!output.empty(), "Draco capture requires --output=FILE.ppm");
            std::array<std::filesystem::path, 2> states;
            states[*dracoCapture] = skinState;
            const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} / dracoFixture;
            WritePpm(
                XOS::Nerion::test::CaptureDraco(renderer, path, states)[*dracoCapture], output);
            return 0;
        }
        if (basisCapture) {
            Expect(!output.empty(), "KTX2 texture capture requires --output=FILE.ppm");
            WritePpm(CaptureBasisTextures(renderer), output);
            return 0;
        }
        if (!webpFixture.empty() || !webpBath.empty()) {
            Expect(!output.empty(), "WebP capture requires --output=FILE.ppm");
            WritePpm(
                webpBath.empty() ? XOS::Nerion::test::CaptureWebpTextures(renderer, webpFixture)
                                 : XOS::Nerion::test::CaptureWebpBath(renderer, webpBath, pose),
                output);
            return 0;
        }
        if (!avifForest.empty()) {
            Expect(!output.empty(), "Forest House capture requires --output=FILE.ppm");
            WritePpm(XOS::Nerion::test::CaptureAvifForest(renderer, avifForest), output);
            return 0;
        }
        if (!normalTangent.empty()) {
            Expect(!output.empty(), "Normal-tangent capture requires --output=FILE.ppm");
            WritePpm(
                XOS::Nerion::test::CaptureNormalTangent(
                    renderer, normalTangent, normalTangentBack, normalTangentIbl),
                output);
            return 0;
        }
        if (instancingCapture) {
            Expect(!output.empty(), "Instancing capture requires --output=FILE.ppm");
            WritePpm(CaptureGltfInstancing(renderer, instancingGlb)[*instancingCapture], output);
            return 0;
        }
        if (materialVariantCapture) {
            Expect(!output.empty(), "Material variant capture requires --output=FILE.ppm");
            const auto frames = XOS::Nerion::test::CaptureGltfMaterialVariants(renderer, false);
            WritePpm(frames[*materialVariantCapture], output);
            return 0;
        }
        if (animationBlendCapture) {
            Expect(!output.empty(), "Animation blend capture requires --output=FILE.ppm");
            WritePpm(XOS::Nerion::test::CaptureAnimationBlend(renderer, animationAdditiveCapture)[*animationBlendCapture],
                     output);
            return 0;
        }
        if (!gaussianReference.empty()) {
            Expect(!output.empty(), "Gaussian reference capture requires --output=FILE.ppm");
            WritePpm(CaptureGaussianReference(renderer, gaussianReference, gaussianHdr), output);
            return 0;
        }
        if (!gaussianOrbitBench.empty()) {
            BenchmarkGaussianOrbit(renderer, options, gaussianOrbitBench, gaussianOrbitCompletion);
            return 0;
        }
        if (gaussianCapture) {
            auto image = TestGaussianSplats(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (wideLineBench) {
            BenchmarkWideLines(renderer, wideLineBench, wideLineCullBench);
            return 0;
        }
        if (wideLineSpatialCapture) {
            Expect(!output.empty(), "Spatial wide lines capture requires --output=FILE");
            XOS::Nerion::Scene scene;
            XOS::Nerion::PerspectiveCamera camera{40};
            XOS::Nerion::sample::FatlineSpatialShowcase showcase{scene};
            showcase.Orbit(camera, -36, 66);
            showcase.ToggleWorldUnits();
            if (*wideLineSpatialCapture) {
                showcase.ToggleDashes();
            }
            renderer.SetClearColor({0.006f, 0.012f, 0.022f, 1});
            renderer.SetOutputTransform({.srgb_ = true});
            const XOS::Nerion::SceneView view{scene, camera};
            WritePpm(renderer.RenderToImage(view, {1920, 1280}, 2), output);
            return 0;
        }
        if (meshInstanceBench) {
            XOS::Nerion::test::VerifyMeshBatches(renderer, true);
            return 0;
        }
        if (pbrPipelineReuse) {
            XOS::Nerion::test::VerifyPbrPipelineReuse(options);
            XOS::Nerion::test::VerifyForwardPipelineLru(options);
            return 0;
        }
        if (renderOrderCapture) {
            Expect(!output.empty(), "Render order reference capture requires --output=FILE");
            WritePpm(TestRenderOrder(renderer), output);
            return 0;
        }
        if (materialBlendingCapture) {
            const auto image = TestMaterialBlending(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (depthControlsCapture) {
            Expect(!output.empty(), "Depth controls reference capture requires --output=FILE");
            WritePpm(TestDepthControls(renderer), output);
            return 0;
        }
        if (customBlendingCapture) {
            const auto image = TestCustomBlending(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (polygonOffsetCapture) {
            const auto image = TestPolygonOffset(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (colorWriteCapture) {
            const auto image = TestColorWrite(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (depthFunctionsCapture) {
            const auto image = TestDepthFunctions(renderer);
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (transparentFacesCapture) {
            Expect(!output.empty(), "Transparent faces reference capture requires --output=FILE");
            WritePpm(TestTransparentFaces(renderer), output);
            return 0;
        }
        if (transmissionBackfacesCapture) {
            Expect(!output.empty(), "Transmission backfaces reference requires --output=FILE");
            WritePpm(TestTransmissionBackfaces(renderer), output);
            return 0;
        }
        if (materialSidesCapture) {
            Expect(!output.empty(), "Material sides reference capture requires --output=FILE");
            WritePpm(TestMaterialSides(renderer), output);
            return 0;
        }
        if (spriteCapture) {
            Expect(!output.empty(), "Sprite reference capture requires --output=FILE");
            WritePpm(TestSprites(renderer), output);
            return 0;
        }
        if (depthMaterialCapture) {
            Expect(!output.empty(), "Depth material reference capture requires --output=FILE");
            WritePpm(TestMeshDepthMaterial(renderer), output);
            return 0;
        }
        if (shadowMaterialCapture) {
            Expect(!output.empty(), "Shadow material reference capture requires --output=FILE");
            WritePpm(TestShadowMaterial(renderer), output);
            return 0;
        }
        if (wireframeCapture) {
            Expect(!output.empty(), "Wireframe reference capture requires --output=FILE");
            WritePpm(TestMeshWireframe(renderer), output);
            return 0;
        }
        if (wideLinesCapture) {
            Expect(!output.empty(), "Wide line reference capture requires --output=FILE");
            WritePpm(TestWideLines(renderer), output);
            return 0;
        }
        if (wideLineAntialiasCapture) {
            Expect(!output.empty(), "Wide line antialias reference capture requires --output=FILE");
            WritePpm(TestWideLineAntialias(renderer), output);
            return 0;
        }
        if (msaaCapture) {
            Expect(!output.empty(), "MSAA reference capture requires --output=FILE");
            WritePpm(TestSceneMsaa(renderer), output);
            return 0;
        }
        if (hdrMsaaCoverage) {
            Expect(!output.empty(), "HDR MSAA coverage capture requires --output=FILE");
            WritePpm(TestHdrMsaaCoverage(renderer), output);
            return 0;
        }
        if (ssaaCapture) {
            Expect(!output.empty(), "SSAA reference capture requires --output=FILE");
            WritePpm(TestSceneSsaa(renderer), output);
            return 0;
        }
        if (taaCapture) {
            Expect(!output.empty(), "TAA reference capture requires --output=FILE");
            WritePpm(TestSceneTaa(renderer), output);
            return 0;
        }
        if (!fbxAnimation.empty()) {
            Expect(!output.empty(), "FBX animation reference capture requires --output=FILE");
            WritePpm(CaptureFbxAnimation(renderer, fbxAnimation, pose), output);
            return 0;
        }
        if (!obj.empty()) {
            Expect(!output.empty(), "OBJ reference capture requires --output=FILE");
            const auto name = obj.filename();
            const bool primitives = name == "obj-primitives.obj" || name == "obj-vertex-cloud.obj";
            WritePpm(primitives ? CaptureObjPrimitives(renderer, obj) : CaptureObjMaterials(renderer, obj), output);
            return 0;
        }
        if (!fbxMorph.empty()) {
            Expect(!output.empty(), "FBX morph reference capture requires --output=FILE");
            WritePpm(CaptureFbxBlendShape(renderer, fbxMorph, pose), output);
            return 0;
        }
        if (!morphDemo.empty()) {
            renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
            renderer.SetPostEffects({XOS::Nerion::PostEffect::FXAA});
            if (output.empty()) {
                VerifyFaceMorphShowcase(renderer, morphDemo);
                std::cout
                    << "Face morph poses, interrupted blending and return to neutral passed\n";
                return 0;
            }
            XOS::Nerion::Scene                 scene;
            XOS::Nerion::sample::MorphShowcase face{scene, morphDemo};
            face.Select(XOS::Nerion::sample::MorphShowcase::IndexOf(morph), 0);
            face.Update(pose);
            WritePpm(
                renderer.RenderToImage(XOS::Nerion::SceneView{scene, face.Camera()}, {480, 480}), output);
            return 0;
        }
        if (!sambaShowcase.empty()) {
#if defined(NXR_HAS_SKIA)
            Expect(!output.empty(), "The Samba showcase capture requires --output=FILE");
            CaptureSambaShowcase(renderer, sambaShowcase, pose, output);
            return 0;
#else
            throw std::logic_error("--samba-skia requires a Skia-enabled build");
#endif
        }
        if (toneMapping) {
            Expect(!output.empty(), "Tone mapping reference capture requires --output=FILE");
            WritePpm(CaptureToneMapping(renderer), output);
            return 0;
        }
        if (hdrAdditiveOutput) {
            Expect(!output.empty(), "HDR additive output capture requires --output=FILE");
            WritePpm(CaptureAdditiveOutput(renderer), output);
            return 0;
        }
        if (fxaaCapture || fxaaViewCapture || fxaaInput || hdrOutput) {
            Expect(!output.empty(), "Post-processing capture requires --output=FILE");
            XOS::Nerion::Scene scene;
            XOS::Nerion::test::PopulateFxaaScene(scene, hdrOutput ? 3 : 1);
            XOS::Nerion::PerspectiveCamera camera{48, 0.1f, 50};
            camera.position_.z_ = 5;
            if (hdrOutput) {
                renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 0.72f, true});
            }
            XOS::Nerion::SceneView view{scene, camera};
            if (fxaaViewCapture) {
                view.SetPostEffects({XOS::Nerion::PostEffect::FXAA});
            } else if (fxaaCapture || hdrOutput) {
                renderer.SetPostEffects({XOS::Nerion::PostEffect::FXAA});
            }
            WritePpm(renderer.RenderToImage(view, {320, 240}), output);
            return 0;
        }
        if (clearcoatReference) {
            Expect(!output.empty(), "Clearcoat reference capture requires --output=FILE");
            WritePpm(TestClearcoat(renderer, *clearcoatReference), output);
            return 0;
        }
        if (anisotropyReference) {
            Expect(!output.empty(), "Anisotropy reference capture requires --output=FILE");
            WritePpm(TestAnisotropy(renderer, *anisotropyReference), output);
            return 0;
        }
        if (iridescenceReference) {
            Expect(!output.empty(), "Iridescence reference capture requires --output=FILE");
            WritePpm(TestIridescence(renderer, *iridescenceReference), output);
            return 0;
        }
        if (sheenReference) {
            Expect(!output.empty(), "Sheen reference capture requires --output=FILE");
            WritePpm(TestSheen(renderer, *sheenReference), output);
            return 0;
        }
        if (roughDiffuseReference) {
            Expect(!output.empty(), "Rough diffuse reference capture requires --output=FILE");
            WritePpm(TestGltfRoughDiffuse(renderer, *roughDiffuseReference, roughDiffuseGlb), output);
            return 0;
        }
        if (dispersionReference) {
            Expect(!output.empty(), "Dispersion reference capture requires --output=FILE");
            WritePpm(TestDispersion(renderer, *dispersionReference), output);
            return 0;
        }
        if (unlitAlphaReference) {
            Expect(!output.empty(), "Unlit glTF coverage capture requires --output=FILE");
            WritePpm(TestGltfUnlitAlpha(renderer), output);
            return 0;
        }
        if (vertexColorReference) {
            Expect(!output.empty(), "Vertex color reference capture requires --output=FILE");
            WritePpm(TestGltfVertexColors(renderer)[*vertexColorReference], output);
            return 0;
        }
        if (uvReference) {
            Expect(!output.empty(), "glTF UV reference capture requires --output=FILE");
            using Convention      = XOS::Nerion::GLTFLoader::TextureTransformConvention;
            const auto convention = khronosUv ? Convention::KHRONOS : Convention::THREE_JS_R187;
            WritePpm(TestGltfOpacity(renderer, convention)[*uvReference], output);
            return 0;
        }
        if (vulkanSmoke) {
            static_cast<void>(CapturePlanarReflection(renderer));
            static_cast<void>(CaptureDepthMirror(renderer));
            static_cast<void>(CaptureShaderPass(renderer));
            static_cast<void>(CaptureSsr(renderer));
            static_cast<void>(CaptureGtao(renderer));
            static_cast<void>(CaptureSao(renderer));
            static_cast<void>(CaptureSsao(renderer));
            TestSavePass(renderer);
            static_cast<void>(TestPostMask(renderer));
            TestScreenReflections(renderer);
            TestAmbientOcclusion(renderer);
            TestScreenLighting(renderer);
            TestHighQualityRendering(renderer);
            TestOffscreenEmission(renderer);
            const XOS::Nerion::ViewGroup empty;
            renderer.SetClearColor({0.2f, 0.4f, 0.8f, 0.5f});
            ExpectPixel(renderer.RenderToImage(empty, {13, 9}), 12, 8, {26, 51, 102, 128});
            renderer.SetTransparentBackground(true);
            ExpectPixel(renderer.RenderToImage(empty, {13, 9}), 12, 8, {0, 0, 0, 0});
            renderer.SetTransparentBackground(false);
            ExpectPixel(renderer.RenderToImage(empty, {15, 7}), 14, 6, {26, 51, 102, 128});
            TestCameraTransforms(renderer);
            TestOrthographicCamera(renderer);
            TestCameraFraming(renderer);
            // Add a farther indexed quad after a nearer box to exercise Vulkan depth writes.
            XOS::Nerion::Scene scene;
            auto       near = std::make_shared<XOS::Nerion::Mesh>(
                XOS::Nerion::Geometry::Box(),
                XOS::Nerion::MeshBasicMaterial{
                          {0, 1, 0, 1}
            });
            scene.Add(near);
            const auto quad = std::make_shared<const XOS::Nerion::Geometry>(
                std::vector<XOS::Nerion::Vertex>{
                    {{-2, -2, -1}, {}},
                    { {2, -2, -1}, {}},
                    { {-2, 2, -1}, {}},
                    {  {2, 2, -1}, {}}
            },
                std::vector<std::uint32_t>{2, 0, 3, 3, 0, 1});
            scene.Add(std::make_shared<XOS::Nerion::Mesh>(
                quad,
                XOS::Nerion::MeshBasicMaterial{
                    {1, 0, 0, 1}
            }));
            const XOS::Nerion::PerspectiveCamera camera;
            const auto image = renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {48, 48});
            ExpectPixel(image, 24, 24, {0, 255, 0, 255});
            ExpectPixel(image, 12, 24, {255, 0, 0, 255});
            TestTextureColorSpace(renderer);
            TestTextureSampling(renderer);
            TestLitMaterials(renderer);
            TestLitAlphaShadows(renderer);
            static_cast<void>(RenderThreeClassicEnvironment(renderer));
            static_cast<void>(RenderThreeClassicEnvironment(renderer, true));
            static_cast<void>(RenderThreeHemisphereLighting(renderer));
            static_cast<void>(RenderThreeLightProbe(renderer));
            TestFogCoverage(renderer);
            static_cast<void>(RenderThreePunctualDecay(renderer));
            TestEnvironment(renderer);
            TestDirectionalEnvironment(renderer);
            TestShadowMaps(renderer);
            TestVertexColorShadows(renderer);
            TestShadowViewReuse(renderer);
            TestTransmission(renderer);
            TestMaterialOpacity(renderer);
            static_cast<void>(TestGltfUnlitAlpha(renderer));
            static_cast<void>(TestGltfVertexColors(renderer));
            static_cast<void>(TestGltfOpacity(
                renderer, XOS::Nerion::GLTFLoader::TextureTransformConvention::KHRONOS));
            static_cast<void>(TestGltfOpacity(
                renderer, XOS::Nerion::GLTFLoader::TextureTransformConvention::THREE_JS_R187));
            TestSpecularReflectance(renderer);
            static_cast<void>(TestClearcoat(renderer, false));
            static_cast<void>(TestClearcoat(renderer, true));
            static_cast<void>(TestAnisotropy(renderer, false));
            static_cast<void>(TestAnisotropy(renderer, true));
            static_cast<void>(TestIridescence(renderer, false));
            static_cast<void>(TestIridescence(renderer, true));
            static_cast<void>(TestSheen(renderer, false));
            static_cast<void>(TestSheen(renderer, true));
            static_cast<void>(TestGltfRoughDiffuse(renderer, false));
            static_cast<void>(TestGltfRoughDiffuse(renderer, true, true));
            static_cast<void>(TestDispersion(renderer, false));
            TestMorphRaster(renderer);
            TestFbxBlendShapeRaster(renderer);
            TestSampleableDepth(renderer);
            TestPostEffects(renderer);
            TestAfterimage(renderer);
            TestTransition(renderer);
            static_cast<void>(TestBokeh(renderer, false));
            static_cast<void>(TestBokeh(renderer, true));
            static_cast<void>(TestUnrealBloom(renderer, false));
            static_cast<void>(TestUnrealBloom(renderer, true));
            static_cast<void>(TestSmaa(renderer));
            static_cast<void>(TestColorLut(renderer));
            static_cast<void>(TestTextureOverlay(renderer));
            static_cast<void>(TestCubeTexturePass(renderer));
            static_cast<void>(TestRenderPixelated(renderer));
            static_cast<void>(TestOutline(renderer));
            static_cast<void>(TestHalftone(renderer));
            static_cast<void>(TestLodLayers(renderer));
            static_cast<void>(TestPoints(renderer));
            TestGltfPointContainers(renderer);
            TestGltfPointMorphContainers(renderer);
            TestGltfTriangleModeContainers(renderer);
            TestGltfLineContainers(renderer);
            TestGltfPunctualLightContainers(renderer);
            TestGltfCameraContainers(renderer);
            static_cast<void>(TestCameraViewOffset(renderer));
            static_cast<void>(TestSceneClipping(renderer));
            static_cast<void>(TestMaterialClipping(renderer));
            TestMaterialShadowClipping(renderer);
            TestMeshoptContainers(renderer);
            XOS::Nerion::test::VerifyDraco(renderer, NXR_TEXTURE_FIXTURES);
            static_cast<void>(CaptureBasisTextures(renderer));
            XOS::Nerion::test::VerifyWebpTextures(renderer);
            XOS::Nerion::test::VerifyAvifTextures();
            static_cast<void>(CaptureGltfInstancing(renderer, true));
            XOS::Nerion::test::VerifyGltfMaterialVariants(renderer);
            static_cast<void>(XOS::Nerion::test::CaptureAnimationBlend(renderer));
            static_cast<void>(XOS::Nerion::test::CaptureAnimationBlend(renderer, true));
            XOS::Nerion::test::VerifyMeshBatches(renderer, false);
            TestLineShadow(renderer);
            static_cast<void>(TestRenderOrder(renderer));
            static_cast<void>(TestMaterialBlending(renderer));
            static_cast<void>(TestCustomBlending(renderer));
            static_cast<void>(TestDepthControls(renderer));
            static_cast<void>(TestDepthFunctions(renderer));
            static_cast<void>(TestColorWrite(renderer));
            static_cast<void>(TestPolygonOffset(renderer));
            static_cast<void>(TestTransparentFaces(renderer));
            static_cast<void>(TestTransmissionBackfaces(renderer));
            static_cast<void>(TestMaterialSides(renderer));
            static_cast<void>(TestSprites(renderer));
            static_cast<void>(TestMeshDepthMaterial(renderer));
            static_cast<void>(TestShadowMaterial(renderer));
            static_cast<void>(TestMeshWireframe(renderer));
            static_cast<void>(TestWideLines(renderer));
            static_cast<void>(TestWideLineAntialias(renderer));
            TestObjLoading(renderer);
            TestObjPrimitiveFixtures(renderer);
            static_cast<void>(CaptureObjMaterials(renderer,
                std::filesystem::path{NXR_TEXTURE_FIXTURES} / "obj-materials.obj"));
            static_cast<void>(TestSceneMsaa(renderer));
            static_cast<void>(TestAlphaToCoverage(renderer));
            static_cast<void>(TestAlphaHash(renderer));
            static_cast<void>(TestBasicMaps(renderer));
            static_cast<void>(TestSceneMaterialOverride(renderer));
            static_cast<void>(TestMaterialGroups(renderer));
            static_cast<void>(TestMorphColors(renderer));
            static_cast<void>(TestInstanceMorphs(renderer));
            XOS::Nerion::test::VerifyMorphCulling(renderer);
            static_cast<void>(XOS::Nerion::test::VerifyDrawRanges(renderer));
            static_cast<void>(TestSceneSsaa(renderer));
            static_cast<void>(TestSceneTaa(renderer));
            TestOutputTransform(renderer);
#if defined(NXR_HAS_SKIA)
            if (renderer.SupportsSkia()) {
                TestSkiaViews(renderer);
                TestRetainedViews(renderer);
                TestHdrSkia(renderer);
            }
#endif
            std::cout
                << "Vulkan PBR, Phong, IBL, soft shadows, glass, deformation, sampled depth, HDR "
                   "and readback passed\n";
            return 0;
        }
        if (!fbx.empty()) {
            TestFbxAsset(renderer, fbx, output);
            return 0;
        }
        if (frostedGlassSamples != 0) {
            Expect(!output.empty(), "Frosted glass capture requires --output=FILE");
            XOS::Nerion::Scene scene;
            const auto camera = XOS::Nerion::sample::ConfigureFrostedGlass(scene);
            scene.SetMsaaSamples(frostedGlassSamples);
            renderer.SetOutputTransform({.linear_hdr_ = true});
            WritePpm(renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {320, 240}), output);
            return 0;
        }
        if (!dragonGallery.empty()) {
            Expect(!output.empty(), "Dragon gallery capture requires --output=FILE.png");
            XOS::Nerion::Scene           scene;
            const auto           camera = XOS::Nerion::sample::ConfigureDragonGallery(scene, dragonGallery);
            const XOS::Nerion::SceneView view{scene, camera};
            renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 0.95f, true});
            renderer.UpdateView(view, {1440, 960});
            renderer.SavePng(view, output);
            return 0;
        }
        if (!dragon.empty()) {
            Expect(dragonRepeat || !output.empty(), "Dragon capture requires --output=FILE");
            XOS::Nerion::Scene scene;
            const auto camera  = XOS::Nerion::sample::ConfigureDragon(scene, dragon, glass, dragonStress);
            scene.environment_ = XOS::Nerion::Environment::Studio();
            // Keep all optical, lighting and color parameters identical across device lifetimes.
            const XOS::Nerion::SceneView view{scene, camera};
            const auto           capture = [&](XOS::Nerion::Isolated& isolated) {
                isolated.SetClearColor(XOS::Nerion::sample::dragonBackground);
                isolated.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
                return isolated.RenderToImage(view, {720, 480});
            };
            const auto image = capture(renderer);
            if (dragonRepeat) {
                constexpr unsigned kCaptureCount   = 12;
                int                maxChannelDelta = 0;
                // New renderer instances exercise fresh shader pipelines and texture allocations.
                for (unsigned index = 1; index < kCaptureCount; ++index) {
                    XOS::Nerion::Isolated repeated(options);
                    const auto    candidate = capture(repeated);
                    Expect(candidate.size_ == image.size_, "Dragon repeat capture has a new size");
                    for (std::size_t byte = 0; byte < image.pixels_.size(); ++byte) {
                        const int sample    = candidate.pixels_[byte];
                        const int reference = image.pixels_[byte];
                        maxChannelDelta = std::max(maxChannelDelta, std::abs(sample - reference));
                    }
                }
                std::cout << "Dragon repeat capture max channel delta: " << maxChannelDelta
                          << "/255 across " << kCaptureCount << " renderer instances\n";
                Expect(maxChannelDelta <= 2, "Dragon shading varied between repeat captures");
            }
            if (!output.empty()) {
                WritePpm(image, output);
            }
            return 0;
        }
        if (!unlitModel.empty()) {
            Expect(!output.empty(), "Unlit model capture requires --output=FILE");
            WritePpm(RenderUnlitModel(renderer, unlitModel), output);
            return 0;
        }
        if (!michelle.empty() || !robot.empty()) {
            Expect(!output.empty(), "Character capture requires --output=FILE");
            WritePpm(
                RenderCharacter(
                    renderer, robot.empty() ? michelle : robot, pose, ibl, !robot.empty(), morph,
                    skinState),
                output);
            return 0;
        }
        if (lambertReference) {
            Expect(!output.empty(), "The Lambert reference scene requires --output=FILE");
            WritePpm(RenderThreeLambertScene(renderer), output);
            return 0;
        }
        if (classicEnvironment || basicEnvironment) {
            Expect(!output.empty(), "The environment reference scene requires --output=FILE");
            WritePpm(RenderThreeClassicEnvironment(renderer, basicEnvironment), output);
            return 0;
        }
        if (hemisphereLighting) {
            Expect(!output.empty(), "The hemisphere reference scene requires --output=FILE");
            WritePpm(RenderThreeHemisphereLighting(renderer), output);
            return 0;
        }
        if (lightProbe) {
            Expect(!output.empty(), "The light-probe reference scene requires --output=FILE");
            WritePpm(RenderThreeLightProbe(renderer), output);
            return 0;
        }
        if (fogReference) {
            Expect(!output.empty(), "The fog reference requires --output=FILE");
            WritePpm(RenderThreeFog(renderer, *fogReference), output);
            return 0;
        }
        if (punctualDecay) {
            Expect(!output.empty(), "The punctual decay reference requires --output=FILE");
            WritePpm(RenderThreePunctualDecay(renderer), output);
            return 0;
        }
        if (rectAreaLight) {
            Expect(!output.empty(), "The rectangular light reference requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureRectAreaLights(renderer), output);
            return 0;
        }
        if (cubeCapture) {
            Expect(!output.empty(), "The cube camera reference requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureCubeCamera(renderer)[*cubeCapture], output);
            return 0;
        }
        if (cubeEnvironmentBenchmark) {
            static_cast<void>(XOS::Nerion::test::CaptureCubeEnvironment(renderer, true));
            return 0;
        }
        if (cubeEnvironmentLarge) {
            const auto images = XOS::Nerion::test::CaptureCubeEnvironment(renderer, false, 256);
            if (!output.empty()) {
                WritePpm(images[0], output);
            }
            std::cout << "256px cube environment update, roughness and HDR radiance passed\n";
            return 0;
        }
        if (cubeEnvironment) {
            Expect(!output.empty(), "The cube environment reference requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureCubeEnvironment(renderer)[*cubeEnvironment], output);
            return 0;
        }
        if (cubeViews) {
            Expect(!output.empty(), "The live cube View fixture requires --output=FILE.png");
            const auto image = XOS::Nerion::test::CaptureCubeViews(renderer);
            XOS::Nerion::Detail::WritePng(image, output, false);
            return 0;
        }
        if (environmentBox) {
            Expect(!output.empty(), "The environment box reference requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureEnvironmentBox(renderer), output);
            return 0;
        }
        if (indirectHistory) {
            Expect(!output.empty(), "The temporal diffuse fixture requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureIndirectHistory(renderer), output);
            return 0;
        }
        if (deformedWorldVisibility) {
            const auto comparison = XOS::Nerion::test::CaptureDeformedWorldVisibility(renderer);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (denseWorldVisibility) {
            const auto comparison = XOS::Nerion::test::CaptureDenseWorldVisibility(
                options, denseWorldTiming);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (worldDiffuseBounces) {
            const auto comparison = XOS::Nerion::test::CaptureWorldDiffuseBounces(
                renderer, worldDiffuseTiming ? &options : nullptr);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (diffuseRelayDetail) {
            const auto comparison = XOS::Nerion::test::CaptureDiffuseRelayDetail(renderer);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (reflectionHistory) {
            Expect(!output.empty(), "The temporal reflection fixture requires --output=FILE");
            WritePpm(XOS::Nerion::test::CaptureReflectionHistory(renderer), output);
            return 0;
        }
        if (worldReflections) {
            const auto comparison = XOS::Nerion::test::CaptureWorldReflections(options);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (litWorldReflections) {
            const auto comparison = XOS::Nerion::test::CaptureLitWorldReflections(renderer);
            if (!output.empty()) {
                WritePpm(comparison, output);
            }
            return 0;
        }
        if (referenceColorSpace || litReference) {
            Expect(!output.empty(), "The Three.js reference scene requires --output=FILE");
            WritePpm(
                litReference ? RenderThreeLitScene(renderer)
                             : RenderThreeReferenceScene(renderer, *referenceColorSpace),
                output);
            return 0;
        }
        if (matcapReference) {
            Expect(!output.empty(), "The Matcap reference scene requires --output=FILE");
            WritePpm(RenderThreeMatcap(renderer, *matcapReference), output);
            return 0;
        }
        if (toonReference) {
            Expect(!output.empty(), "The Toon reference scene requires --output=FILE");
            WritePpm(RenderThreeToon(renderer), output);
            return 0;
        }
        if (screenReflections) {
            Expect(!output.empty(), "Screen reflection capture requires --output=FILE");
            WritePpm(RenderScreenReflections(renderer, 0.05f, *screenReflections), output);
            return 0;
        }
        if (!screenLighting.empty()) {
            if (screenLighting == "quality-bench" || screenLighting == "quality-bench-still") {
                XOS::Nerion::test::BenchmarkHighQualityReflectionRoom(
                    options, screenLighting == "quality-bench-still");
                return 0;
            }
            Expect(!output.empty(), "Screen lighting capture requires --output=FILE");
            Expect(
                screenLighting == "all" || screenLighting == "off" || screenLighting == "gi" ||
                    screenLighting == "ao" || screenLighting == "ao-horizon" ||
                    screenLighting == "ssr" || screenLighting == "quality-spiral" ||
                    screenLighting == "gi-ao" || screenLighting == "gi-screen" ||
                    screenLighting == "screen-only" || screenLighting == "quality",
                "Unknown screen lighting mode");
            XOS::Nerion::Scene scene;
            const auto         camera = XOS::Nerion::sample::ConfigureIndirectLight(scene);
            scene.shadows_enabled_    = screenShadows;
            const bool high = screenLighting == "quality" || screenLighting == "quality-spiral";
            scene.SetHighQualityRendering(high);
            const bool all = screenLighting == "all" || screenLighting == "screen-only";
            if (all || screenLighting == "gi" || screenLighting == "gi-ao" ||
                screenLighting == "gi-screen") {
                Expect(
                    renderer.SupportsScreenSpaceIndirectLight(), "Screen-space GI is unavailable");
                scene.SetScreenSpaceIndirectLight(
                    XOS::Nerion::ScreenSpaceIndirectLightOptions{
                        .mesh_emitters_ =
                            screenLighting != "screen-only" && screenLighting != "gi-screen"});
            }
            if (all || screenLighting == "ao" || screenLighting == "gi-ao" ||
                screenLighting == "ao-horizon" || screenLighting == "quality-spiral") {
                Expect(
                    renderer.SupportsScreenSpaceAmbientOcclusion(),
                    "Screen-space AO is unavailable");
                scene.SetScreenSpaceAmbientOcclusion(
                    XOS::Nerion::ScreenSpaceAmbientOcclusionOptions{
                        .horizon_visibility_ = screenLighting == "ao-horizon"});
            }
            if (all || screenLighting == "ssr") {
                Expect(
                    renderer.SupportsScreenSpaceReflections(), "Screen-space SSR is unavailable");
                scene.SetScreenSpaceReflections(XOS::Nerion::ScreenSpaceReflectionOptions{});
            }
            renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
            if (screenFxaa) {
                renderer.SetPostEffects({XOS::Nerion::PostEffect::FXAA});
            }
            const XOS::Nerion::SceneView     view{scene, camera};
            constexpr XOS::Nerion::PixelSize size{960, 640};
            if (scene.IsHighQualityRenderingEnabled()) {
                // Settle the preset's history with the same View used for export.
                for (unsigned frame = 0; frame < screenHistoryFrames; ++frame) {
                    renderer.UpdateView(view, size);
                }
            }
            const auto frame = renderer.RenderToImage(view, size);
            if (screenLighting == "quality" && screenShadows && !screenFxaa &&
                screenHistoryFrames == kScreenHistoryFrames) {
                XOS::Nerion::test::CheckRoughReflectionRoom(frame);
            }
            WritePpm(frame, output);
            return 0;
        }
        TestCompositing(renderer);
        TestCameraTransforms(renderer);
        TestOrthographicCamera(renderer);
        TestCameraFraming(renderer);
        TestTextureColorSpace(renderer);
        TestTextureSampling(renderer);
        TestSampleableDepth(renderer);
        TestScreenReflections(renderer);
        static_cast<void>(CaptureSsao(renderer));
        static_cast<void>(CaptureSao(renderer));
        static_cast<void>(CaptureGtao(renderer));
        static_cast<void>(CaptureSsr(renderer));
        static_cast<void>(CapturePlanarReflection(renderer));
        static_cast<void>(CaptureDepthMirror(renderer));
        static_cast<void>(CaptureShaderPass(renderer));
        TestAmbientOcclusion(renderer);
        TestScreenLighting(renderer);
        TestHighQualityRendering(renderer);
        TestOffscreenEmission(renderer);
        TestPostEffects(renderer);
        TestAfterimage(renderer);
        TestTransition(renderer);
        static_cast<void>(TestPostMask(renderer));
        TestSavePass(renderer);
        static_cast<void>(TestBokeh(renderer, false));
        static_cast<void>(TestBokeh(renderer, true));
        static_cast<void>(TestUnrealBloom(renderer, false));
        static_cast<void>(TestUnrealBloom(renderer, true));
        static_cast<void>(TestSmaa(renderer));
        static_cast<void>(TestColorLut(renderer));
        static_cast<void>(TestTextureOverlay(renderer));
        static_cast<void>(TestCubeTexturePass(renderer));
        static_cast<void>(TestRenderPixelated(renderer));
        static_cast<void>(TestOutline(renderer));
        static_cast<void>(TestHalftone(renderer));
        static_cast<void>(TestLodLayers(renderer));
        static_cast<void>(TestPoints(renderer));
        TestGltfPointContainers(renderer);
        TestGltfPointMorphContainers(renderer);
        TestGltfTriangleModeContainers(renderer);
        TestGltfLineContainers(renderer);
        TestGltfPunctualLightContainers(renderer);
        TestGltfCameraContainers(renderer);
        static_cast<void>(TestCameraViewOffset(renderer));
        static_cast<void>(TestSceneClipping(renderer));
        static_cast<void>(TestMaterialClipping(renderer));
        TestMaterialShadowClipping(renderer);
        TestMeshoptContainers(renderer);
        XOS::Nerion::test::VerifyDraco(renderer, NXR_TEXTURE_FIXTURES);
        static_cast<void>(CaptureBasisTextures(renderer));
        XOS::Nerion::test::VerifyWebpTextures(renderer);
        XOS::Nerion::test::VerifyAvifTextures();
        static_cast<void>(CaptureGltfInstancing(renderer, false));
        XOS::Nerion::test::VerifyGltfMaterialVariants(renderer);
        static_cast<void>(XOS::Nerion::test::CaptureAnimationBlend(renderer));
        static_cast<void>(XOS::Nerion::test::CaptureAnimationBlend(renderer, true));
        XOS::Nerion::test::VerifyMeshBatches(renderer, false);
        TestLineShadow(renderer);
        static_cast<void>(TestRenderOrder(renderer));
        static_cast<void>(TestMaterialBlending(renderer));
        static_cast<void>(TestCustomBlending(renderer));
        static_cast<void>(TestDepthControls(renderer));
        static_cast<void>(TestDepthFunctions(renderer));
        static_cast<void>(TestColorWrite(renderer));
        static_cast<void>(TestPolygonOffset(renderer));
        static_cast<void>(TestTransparentFaces(renderer));
        static_cast<void>(TestTransmissionBackfaces(renderer));
        static_cast<void>(TestMaterialSides(renderer));
        static_cast<void>(TestSprites(renderer));
        static_cast<void>(TestMeshDepthMaterial(renderer));
        static_cast<void>(TestShadowMaterial(renderer));
        static_cast<void>(TestMeshWireframe(renderer));
        static_cast<void>(TestWideLines(renderer));
        static_cast<void>(TestWideLineAntialias(renderer));
        static_cast<void>(TestSceneMsaa(renderer));
        static_cast<void>(TestAlphaToCoverage(renderer));
        static_cast<void>(TestAlphaHash(renderer));
        static_cast<void>(TestBasicMaps(renderer));
        static_cast<void>(TestLitSurfaceMaps(renderer));
        renderer.SetTransparentBackground(false);
        static_cast<void>(TestSceneMaterialOverride(renderer));
        static_cast<void>(TestMaterialGroups(renderer));
        static_cast<void>(TestMorphColors(renderer));
        static_cast<void>(TestInstanceMorphs(renderer));
        XOS::Nerion::test::VerifyMorphCulling(renderer);
        static_cast<void>(XOS::Nerion::test::VerifyDrawRanges(renderer));
        static_cast<void>(TestSceneSsaa(renderer));
        static_cast<void>(TestSceneTaa(renderer));
        TestTorusKnotGeometry();
        TestIndexedGeometry(renderer);
        TestObjLoading(renderer);
        TestObjPrimitiveFixtures(renderer);
        static_cast<void>(CaptureObjMaterials(renderer,
            std::filesystem::path{NXR_TEXTURE_FIXTURES} / "obj-materials.obj"));
        TestLitMaterials(renderer);
        TestLitAlphaShadows(renderer);
        static_cast<void>(RenderThreeClassicEnvironment(renderer));
        static_cast<void>(RenderThreeClassicEnvironment(renderer, true));
        static_cast<void>(RenderThreeHemisphereLighting(renderer));
        static_cast<void>(RenderThreeLightProbe(renderer));
        TestFogCoverage(renderer);
        static_cast<void>(RenderThreePunctualDecay(renderer));
        static_cast<void>(XOS::Nerion::test::CaptureRectAreaLights(renderer));
        TestEnvironment(renderer);
        TestDirectionalEnvironment(renderer);
        TestOutputTransform(renderer);
#if defined(NXR_HAS_SKIA)
        if (renderer.SupportsSkia()) {
            TestHdrSkia(renderer);
        }
#endif
        // Clearing the renderer should preserve the configured color across transparency changes.
        const XOS::Nerion::ViewGroup empty;
        renderer.SetClearColor({0.2f, 0.4f, 0.6f, 1});
        renderer.SetTransparentBackground(true);
        ExpectPixel(renderer.RenderToImage(empty, {2, 2}), 0, 0, {0, 0, 0, 0});
        renderer.SetTransparentBackground(false);
        ExpectPixel(renderer.RenderToImage(empty, {2, 2}), 0, 0, {51, 102, 153, 255});
        // Last test image available for offline inspection.
        auto image = TestDepth(renderer);
        if (!output.empty()) {
            WritePpm(image, output);
        }
        TestTransmission(renderer);
        TestMaterialOpacity(renderer);
        static_cast<void>(TestGltfUnlitAlpha(renderer));
        static_cast<void>(TestGltfVertexColors(renderer));
        static_cast<void>(TestGltfOpacity(
            renderer, XOS::Nerion::GLTFLoader::TextureTransformConvention::KHRONOS));
        static_cast<void>(TestGltfOpacity(
            renderer, XOS::Nerion::GLTFLoader::TextureTransformConvention::THREE_JS_R187));
        TestSpecularReflectance(renderer);
        static_cast<void>(TestClearcoat(renderer, false));
        static_cast<void>(TestClearcoat(renderer, true));
        static_cast<void>(TestAnisotropy(renderer, false));
        static_cast<void>(TestAnisotropy(renderer, true));
        static_cast<void>(TestIridescence(renderer, false));
        static_cast<void>(TestIridescence(renderer, true));
        static_cast<void>(TestSheen(renderer, false));
        static_cast<void>(TestSheen(renderer, true));
        static_cast<void>(TestGltfRoughDiffuse(renderer, false));
        static_cast<void>(TestGltfRoughDiffuse(renderer, true, true));
        static_cast<void>(TestDispersion(renderer, false));
        TestShadowMaps(renderer);
        TestVertexColorShadows(renderer);
        TestShadowViewReuse(renderer);
        TestMorphRaster(renderer);
        TestFbxBlendShapeRaster(renderer);
#if defined(NXR_HAS_SKIA)
        if (renderer.SupportsSkia()) {
            TestSkiaViews(renderer);
            TestRetainedViews(renderer);
        }
#endif
        static_cast<void>(XOS::Nerion::test::CaptureCubeCamera(renderer));
        static_cast<void>(XOS::Nerion::test::CaptureCubeEnvironment(renderer));
        static_cast<void>(XOS::Nerion::test::CaptureEnvironmentBox(renderer));
        if (renderer.SupportsScreenSpaceIndirectLight()) {
            static_cast<void>(XOS::Nerion::test::CaptureIndirectHistory(renderer));
        }
        if (renderer.SupportsScreenSpaceReflections()) {
            static_cast<void>(XOS::Nerion::test::CaptureReflectionHistory(renderer));
        }
        std::cout << "Scene, geometry, depth, textures, morph and skin, lit materials, shadows, "
                     "opacity, transmission, and composition passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
